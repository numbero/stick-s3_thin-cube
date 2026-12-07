import Foundation

/// Typed, once-per-attempt milestones: callers cannot attach credentials or PCM.
public struct ConnectionTimeline: Sendable {
    public enum Stage: String, Codable, Sendable {
        case started, discovered, channel, services, characteristics
        case connectRequested = "connect_requested", credentialStarted = "credential_started"
        case pairingRequired = "pairing_required", pairingSubmitted = "pairing_submitted"
        case controlSubscribed = "control_subscribed", audioSubscribed = "audio_subscribed"
        case info, credential, challenge, authenticated, status
        case controlReady = "control_connected", audioStarted = "audio_started", audioReady = "audio_bridge_ready"
        case heartbeatSent = "heartbeat_sent", firstAudio = "first_audio"
        case blePairingInvalid = "ble_pairing_invalid", blePairingSuspected = "ble_pairing_suspected"
        case redirected, failed, cancelled
    }
    public enum Phase: String, Codable, Sendable {
        case discovery, link, services, characteristics, subscription, credentials, pairing, authentication, control
        case deviceInfo = "device_info", transportSwitch = "transport_switch"
    }
    public enum FailureReason: String, Codable, Sendable {
        case connection, timeout
        case statusTimeout = "status_timeout", pairingInformationRemoved = "pairing_information_removed"
    }
    public struct ErrorCode: Codable, Equatable, Sendable {
        public enum Domain: String, Codable, Sendable {
            case bluetooth = "CBErrorDomain", bluetoothATT = "CBATTErrorDomain", bluetoothState = "CBManagerState"
            case url = "NSURLErrorDomain", network = "kCFErrorDomainCFNetwork", posix = "NSPOSIXErrorDomain"
            case osStatus = "NSOSStatusErrorDomain", cocoa = "NSCocoaErrorDomain", http = "HTTP"
        }
        public let domain: Domain
        public let code: Int

        public init(domain: Domain, code: Int) { self.domain = domain; self.code = code }
        public init?(_ error: Error) {
            let value = error as NSError
            guard let domain = Domain(rawValue: value.domain) else { return nil }
            self.init(domain: domain, code: value.code)
        }
    }
    public struct Failure: Codable, Sendable {
        public let phase: Phase
        public let reason: FailureReason
        public let error: ErrorCode?
    }
    public struct Record: Codable, Sendable {
        public let attempt: UUID, transport: String, stage: Stage
        public let elapsedMs: Double, stepMs: Double
        public let failure: Failure?
    }
    public struct RetryRecord: Encodable, Sendable {
        public let event = "retry_scheduled"
        public let attempt: UUID
        public let delayMs: Double
    }
    public private(set) var attempt: UUID?
    public private(set) var records: [Record] = []
    private var started = 0.0, previous = 0.0
    private var transport = "", ended = false
    private var phase = Phase.discovery
    private var capturedError: ErrorCode?
    public init() {}
    public mutating func begin(attempt: UUID, transport: String, now: TimeInterval) -> Record {
        self.attempt = attempt; self.transport = transport; started = now; previous = now
        records = []; ended = false; capturedError = nil
        phase = transport == "wifi" ? .deviceInfo : .discovery
        return mark(.started, attempt: attempt, now: now)!
    }
    public mutating func setPhase(_ phase: Phase, attempt: UUID) {
        guard self.attempt == attempt, !ended else { return }
        self.phase = phase
    }
    public mutating func captureError(_ error: ErrorCode, attempt: UUID) {
        guard self.attempt == attempt, !ended else { return }
        capturedError = error
    }
    public mutating func fail(attempt: UUID, now: TimeInterval, reason: FailureReason,
                              phase: Phase? = nil, error: ErrorCode? = nil) -> Record? {
        append(.failed, attempt: attempt, now: now,
               failure: Failure(phase: phase ?? self.phase, reason: reason, error: capturedError ?? error))
    }
    public func retryScheduled(after attempt: UUID, delay: TimeInterval) -> RetryRecord? {
        let milliseconds = delay * 1000
        guard self.attempt == attempt, records.last?.stage == .failed, milliseconds.isFinite, milliseconds >= 0 else { return nil }
        return RetryRecord(attempt: attempt, delayMs: milliseconds)
    }
    public mutating func mark(_ stage: Stage, attempt: UUID, now: TimeInterval) -> Record? {
        append(stage, attempt: attempt, now: now, failure: nil)
    }
    private mutating func append(_ stage: Stage, attempt: UUID, now: TimeInterval, failure: Failure?) -> Record? {
        guard self.attempt == attempt, !ended, now.isFinite, now >= previous,
              !records.contains(where: { $0.stage == stage }) else { return nil }
        let row = Record(attempt: attempt, transport: transport, stage: stage,
                         elapsedMs: (now-started)*1000, stepMs: (now-previous)*1000, failure: failure)
        records.append(row); previous = now
        if stage == .failed || stage == .cancelled { ended = true }
        switch stage {
        case .connectRequested: phase = .link
        case .channel: phase = .services
        case .services: phase = .characteristics
        case .characteristics: phase = .subscription
        case .credentialStarted: phase = .credentials
        case .authenticated: phase = .control
        default: break
        }
        return row
    }
}
