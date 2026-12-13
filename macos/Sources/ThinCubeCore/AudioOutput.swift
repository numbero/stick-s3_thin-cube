import Foundation

/// BlackHole 2ch exposes the same master control on both sides of the loopback.
/// Prefer the input control, which is what the receiving app uses.
public struct BlackHoleStatus: Equatable, Sendable {
    public let alive: Bool, rate: Double?, muted: Bool?, volume: Float?, decibels: Float?

    public init(alive: Bool, rate: Double?, muted: Bool?, volume: Float?, decibels: Float?) {
        self.alive = alive
        self.rate = rate
        self.muted = muted
        self.volume = volume
        self.decibels = decibels
    }
    public var needsPreparation: Bool { !alive || rate != 48000 }
    public var silenced: Bool { muted == true || volume == 0 }
    public var canRestoreVolume: Bool {
        guard !needsPreparation, muted == false, let volume else { return false }
        return volume >= 0 && volume < 1
    }
    public var warning: String? {
        if !alive { return "BlackHole 2ch 不可用，请重新准备音频。" }
        if rate != 48000 {
            guard let rate, rate.isFinite else { return "无法读取 BlackHole 采样率，请重新准备音频。" }
            return String(format: "BlackHole 当前为 %.1f kHz。点击“准备音频”切换到 48 kHz，会影响共用它的应用。", rate / 1000)
        }
        if muted == true { return "BlackHole 已静音" }
        if volume == 0 { return "BlackHole 音量为零" }
        if let decibels, decibels.isFinite, decibels <= -12 {
            return String(format: "BlackHole 衰减 %.0f dB，声音偏小时请检查系统输入音量。", -decibels)
        }
        return nil
    }
}

/// BlackHole readiness is separate from whether the microphone is transmitting.
public enum AudioRouteState: String, Sendable {
    case offline = "等待设备", preparing = "准备中", unavailable = "未就绪"
    case muted = "已静音", zero = "共享音量为零", attenuated = "音量偏低", ready = "输出已就绪"

    public init(connected: Bool, preparing: Bool, prepared: Bool, status: BlackHoleStatus?) {
        guard connected else { self = .offline; return }
        guard !preparing else { self = .preparing; return }
        guard prepared, let status, !status.needsPreparation else { self = .unavailable; return }
        if status.muted == true { self = .muted }
        else if status.volume == 0 { self = .zero }
        else if status.warning != nil { self = .attenuated }
        else { self = .ready }
    }
}

/// A successful HAL write only submits a request. Re-read the same device
/// before starting the audio unit or reporting that its volume was restored.
public enum BlackHoleSetting: Sendable {
    case rate, standardVolume

    public struct Failure: LocalizedError {
        public let errorDescription: String?
        public let status: BlackHoleStatus
        init(_ message: String, _ status: BlackHoleStatus) {
            errorDescription = message
            self.status = status
        }
    }

    @MainActor public func confirm(allowChange: Bool,
                                  read: () async throws -> BlackHoleStatus,
                                  write: () async throws -> Void,
                                  pause: () async throws -> Void = { try await Task.sleep(nanoseconds: 50_000_000) }) async throws -> BlackHoleStatus {
        var check = 0
        while true {
            try Task.checkCancellation()
            let state = try await read()
            try Task.checkCancellation()
            guard state.alive else { throw Failure("BlackHole 已断开，请重新准备音频。", state) }
            switch self {
            case .rate:
                if state.rate == 48000 { return state }
                guard allowChange, state.rate != nil else {
                    throw Failure(state.warning ?? "请检查 BlackHole 采样率。", state)
                }
            case .standardVolume:
                guard !state.needsPreparation, state.muted == false else {
                    throw Failure(state.warning ?? "无法确认 BlackHole 静音状态。", state)
                }
                if state.volume == 1 { return state }
                guard allowChange, state.canRestoreVolume else {
                    throw Failure("无法确认 BlackHole 音量，请检查系统声音设置。", state)
                }
            }
            if check == 20 {
                throw Failure(self == .rate ? "BlackHole 尚未切换到 48 kHz，请检查其他音频应用后重试。"
                                            : "未能确认 BlackHole 已恢复到 0 dB，请检查系统声音设置。", state)
            }
            if check == 0 { try await write() }
            check += 1
            try await pause()
        }
    }
}

public struct AudioMeter: Equatable, Sendable {
    public enum Phase: Sendable { case preparing, playing, interrupted }
    public private(set) var phase = Phase.preparing
    public private(set) var peak: Float = 0
    /// Recent output levels, oldest first. Collected by the existing UI meter,
    /// never on the audio callback. Silence advances the trace too.
    public static let historyLimit = 60
    public private(set) var levels: [Double] = []
    public private(set) var low = false
    private var highUntil: TimeInterval = 0
    private var lowSince: TimeInterval?
    public private(set) var high = false
    public init() {}

    public var dBFS: Double? { peak > 0 ? 20 * log10(Double(peak)) : nil }
    public var level: Double { min(1, max(0, ((dBFS ?? -60) + 60) / 60)) }
    public mutating func update(_ session: JitterBuffer.Session?, at now: TimeInterval) {
        guard let session, session.active else { self = Self(); return }
        if session.interrupted(at: now) {
            self = Self()
            phase = .interrupted
            return
        }
        guard session.firstOutputMs != nil else { self = Self(); return }
        phase = .playing
        peak = session.peak
        if levels.count == Self.historyLimit { levels.removeFirst() }
        levels.append(level)
        // Keep a near-full-scale transient visible, but never flag a silent pause.
        let db = dBFS ?? -.infinity
        if db >= -1 { highUntil = now + 1 }
        high = now < highUntil
        if !high && (-55 ..< -36).contains(db) {
            if lowSince == nil { lowSince = now }
            low = now - (lowSince ?? now) >= 1
        } else {
            lowSince = nil
            low = false
        }
    }
}
