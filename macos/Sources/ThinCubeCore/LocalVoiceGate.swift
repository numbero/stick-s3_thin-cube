/// Explicit stop and connection baselining wait for a standby snapshot.
/// Temporary work blocks output only for its lifetime; rejecting that work
/// cannot leave a stop latched or clear a separate explicit stop.
public struct LocalVoiceGate: Sendable {
    public private(set) var waitingForStandby = false
    public private(set) var pendingStart: Double?
    public init() {}
    public mutating func waitForStandby() { waitingForStandby = true; pendingStart = nil }
    /// Allow a pending start to be stopped even before capture is ready.
    /// The device waits up to five seconds for capture, plus a status round trip.
    public mutating func requestStart(at now: Double) -> Bool {
        guard !waitingForStandby, pendingStart == nil else { return false }
        pendingStart = now
        return true
    }
    public mutating func cancelStart() { pendingStart = nil }
    public func startTimedOut(at now: Double) -> Bool {
        guard let pendingStart else { return false }
        return now - pendingStart >= 6
    }
    public mutating func observe(streaming: Bool) {
        if streaming { pendingStart = nil }
        else { waitingForStandby = false }
    }
    public mutating func reset() { self = Self() }
    public func blocksOutput(switching: Bool, updating: Bool) -> Bool {
        waitingForStandby || switching || updating
    }
}
