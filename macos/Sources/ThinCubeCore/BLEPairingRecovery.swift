import Foundation

public struct BLEPairingRecovery: Sendable {
    public enum Failure: LocalizedError, Sendable {
        case pairingInformationRemoved
        case openingTimedOut(recentAdvertisement: TimeInterval?)

        public var errorDescription: String? {
            switch self {
            case .pairingInformationRemoved: return "macOS 报告系统蓝牙配对已失效。"
            case .openingTimedOut: return "设备蓝牙暂不可达，正在等待设备。"
            }
        }
    }

    public enum Guidance: Equatable, Sendable { case confirmed, suspected }

    private var timeouts: (host: String, first: TimeInterval, lastAdvertisement: TimeInterval, count: Int)?

    public init() {}

    public mutating func reset() { timeouts = nil }

    public mutating func record(_ failure: Failure, host: String, now: TimeInterval) -> Guidance? {
        switch failure {
        case .pairingInformationRemoved:
            reset()
            return .confirmed
        case .openingTimedOut(let advertisement):
            guard let advertisement else { reset(); return nil }
            // Cached peripherals and sparse failures are common when the device is offline.
            guard let previous = timeouts, previous.host == host, now - previous.first <= 90 else {
                timeouts = (host, now, advertisement, 1)
                return nil
            }
            guard advertisement > previous.lastAdvertisement else { reset(); return nil }
            let count = previous.count + 1
            if count < 3 {
                timeouts = (host, previous.first, advertisement, count)
                return nil
            }
            reset()
            return .suspected
        }
    }
}
