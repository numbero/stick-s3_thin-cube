import Foundation
import os

// Bounded reorder storage, 40ms pre-roll, silence on loss, and occupancy-based clock correction.
// The render callback uses try(), so it never waits on the UDP writer.
public final class JitterBuffer: @unchecked Sendable {
    public struct Statistics: Sendable {
        public let receivedFrames: UInt64, renderedSamples: UInt64, concealedFrames: UInt64, waitingSamples: UInt64
        public let peak: Float
    }
    /// A single authorized stream, independent of the lifetime counters used by UDP.
    /// Keep the last finished stream for inspection, never its audio or cookie.
    public struct Session: Sendable {
        public fileprivate(set) var active = false
        public fileprivate(set) var firstSequence: UInt32?
        public fileprivate(set) var firstOutputMs: Double?
        public fileprivate(set) var receivedFrames: UInt64 = 0, renderedSamples: UInt64 = 0
        public fileprivate(set) var concealedFrames: UInt64 = 0, renderMisses: UInt64 = 0
        public fileprivate(set) var missedSamples: UInt64 = 0, discardedFrames: UInt64 = 0
        public fileprivate(set) var maxQueuedFrames = 0
        public fileprivate(set) var longestArrivalMs = 0.0, longestCallbackMs = 0.0
        fileprivate var lastArrival: TimeInterval?, lastCallback: TimeInterval?
        public fileprivate(set) var initialWait: UInt64 = 0, rebufferWait: UInt64 = 0
        public fileprivate(set) var queuedAtEnd = 0
        public fileprivate(set) var longestGapMs = 0.0
        public fileprivate(set) var peak: Float = 0
        public fileprivate(set) var sessionPeak: Float = 0
        fileprivate var opened = 0.0, lastOutputEnd: Double?
        fileprivate var gapSamples = 0

        public func interrupted(at now: TimeInterval) -> Bool {
            active && now - (lastOutputEnd ?? opened) >= 0.2
        }
        public func interruption(at now: TimeInterval) -> String? {
            guard interrupted(at: now) else { return nil }
            switch (now - (lastArrival ?? opened) >= 0.2, now - (lastCallback ?? opened) >= 0.2) {
            case (true, true): return "收帧和音频回调均已停顿"
            case (true, false): return "Mac 未收到新的有效音频帧"
            case (false, true): return "仍在收帧，Mac 音频回调停顿"
            case (false, false): return "等待缓冲恢复输出"
            }
        }
        fileprivate mutating func observeArrival(at now: TimeInterval) {
            if let lastArrival { longestArrivalMs = max(longestArrivalMs, (now - lastArrival) * 1000) }
        }
        fileprivate mutating func wait(_ count: Int) {
            if lastOutputEnd == nil { initialWait &+= UInt64(count) }
            else { rebufferWait &+= UInt64(count); gapSamples += count }
        }
        fileprivate mutating func updateGap(at now: TimeInterval) {
            guard let lastOutputEnd else { return }
            // Also detect a stopped HAL callback, which adds no waiting samples.
            let stall = now - lastOutputEnd
            longestGapMs = max(longestGapMs, Double(gapSamples) / 48, stall >= 0.2 ? stall * 1000 : 0)
        }
    }
    private let lock = NSLock()
    // The audio callback must never wait for a writer, including for diagnostics.
    private struct Callbacks {
        var misses: UInt64 = 0, missingSamples: UInt64 = 0
        var last: TimeInterval?, longestMs = 0.0
        mutating func record(at now: TimeInterval, missed: Int) {
            if let last { longestMs = max(longestMs, (now - last) * 1000) }
            last = now
            if missed > 0 { misses &+= 1; missingSamples &+= UInt64(missed) }
        }
    }
    private let callbacks = OSAllocatedUnfairLock(initialState: Callbacks())
    private var session: Session?
    private var pcm = [Float](repeating: 0, count: 64 * 480)
    private var slots = [UInt32?](repeating: nil, count: 64)
    private var expected: UInt32?
    private var offset = 0.0, playing = false, started = false
    private var cookie = Data()
    private var occupancy = 0
    private var floor: UInt32 = 0
    public private(set) var lostFrames: UInt64 = 0
    private var receivedFrames: UInt64 = 0, renderedSamples: UInt64 = 0
    private var waitingSamples: UInt64 = 0
    private var peak: Float = 0

    public init() {}
    public func statistics() -> Statistics {
        lock.lock(); defer { lock.unlock() }
        return Statistics(receivedFrames: receivedFrames, renderedSamples: renderedSamples, concealedFrames: lostFrames, waitingSamples: waitingSamples, peak: peak)
    }
    public static var uptime: TimeInterval { Double(DispatchTime.now().uptimeNanoseconds) / 1e9 }
    private func collectTiming(at now: TimeInterval) {
        let clock = callbacks.withLock { $0 }
        session?.lastCallback = clock.last
        session?.longestCallbackMs = max(clock.longestMs, (now - (clock.last ?? now)) * 1000)
        session?.renderMisses = clock.misses
        session?.missedSamples = clock.missingSamples
        session?.observeArrival(at: now)
        session?.updateGap(at: now)
    }
    /// Single consumer. Only the meter peak resets on read.
    public func takeSessionSnapshot(at time: TimeInterval? = nil) -> Session? {
        lock.lock(); defer { lock.unlock() }
        if session?.active == true {
            collectTiming(at: time ?? Self.uptime)
            defer { session?.peak = 0 }
            return session
        }
        return session
    }
    @discardableResult public func setSession(_ hex: String?, at time: TimeInterval? = nil) -> Bool {
        let next = hex.flatMap(Data.init(hex:)) ?? Data()
        lock.lock(); defer { lock.unlock() }
        guard next != cookie else { return false }
        let now = time ?? Self.uptime
        if next.isEmpty {
            collectTiming(at: now)
            session?.active = false
            session?.queuedAtEnd = occupancy
            session?.peak = 0
        } else {
            callbacks.withLock { $0 = Callbacks() }
            session = Session(active: true, opened: now)
        }
        cookie = next; reset()
        return true
    }
    public func flush() { lock.lock(); reset(); lock.unlock() }
    private func reset() {
        slots = [UInt32?](repeating: nil, count: 64); expected = nil
        offset = 0; playing = false; started = false; occupancy = 0; floor = 0
    }
    public func accept(_ data: Data, at time: TimeInterval? = nil) {
        lock.lock(); defer { lock.unlock() }
        guard let packet = AudioPacket(data: data, session: cookie) else { return }
        store(sequence: packet.sequence, samples: packet.samples, at: time ?? Self.uptime)
    }
    public func accept(_ frame: AudioFrame, at time: TimeInterval? = nil) {
        lock.lock(); defer { lock.unlock() }
        guard cookie.count == 16, frame.session == cookie, frame.samples.count == 480 else { return }
        store(sequence: frame.sequence, samples: frame.samples, at: time ?? Self.uptime)
    }
    private func store(sequence: UInt32, samples: [Float], at now: TimeInterval) {
        if let base = expected {
            let distance = Int32(bitPattern: sequence &- base)
            if distance < 0 {
                guard !playing, !started, distance > -64 else { return }
                expected = sequence
            } else if distance >= 64 {
                session?.discardedFrames &+= UInt64(occupancy)
                reset(); expected = sequence
            }
        } else {
            if started && Int32(bitPattern: sequence &- floor) < 0 { return }
            expected = sequence
        }
        let slot = Int(sequence % 64)
        if slots[slot] == sequence { return }
        receivedFrames &+= 1
        session?.observeArrival(at: now)
        session?.lastArrival = now
        session?.receivedFrames &+= 1
        if session?.firstSequence == nil { session?.firstSequence = sequence }
        peak = samples.reduce(0) { max($0, abs($1)) }
        if slots[slot] == nil { occupancy += 1 }
        if occupancy > (session?.maxQueuedFrames ?? 0) { session?.maxQueuedFrames = occupancy }
        slots[slot] = sequence
        let base = slot * 480
        for i in 0..<480 { pcm[base+i] = samples[i] }
    }
    public func render(into output: UnsafeMutablePointer<Float>, count: Int, at time: TimeInterval? = nil) {
        output.initialize(repeating: 0, count: count)
        let now = time ?? Self.uptime
        let acquired = lock.try()
        _ = callbacks.withLockIfAvailable { $0.record(at: now, missed: acquired ? 0 : count) }
        guard acquired else { return }
        defer { lock.unlock() }
        guard cookie.count == 16, var stream = session else { return }
        defer { session = stream }
        guard let first = expected, playing || occupancy >= 4 else {
            waitingSamples &+= UInt64(count)
            stream.wait(count)
            return
        }
        if !playing {
            playing = true; started = true
        }
        stream.updateGap(at: now)
        var lastValid = -1
        var blockPeak: Float = 0
        var seq = first
        // A burst of late packets or a stalled HAL can leave hundreds of ms of
        // stale speech. Trim once per render, after the burst, keeping 60 ms.
        // Count actual occupied slots, not sequence gaps (loss is not backlog).
        if occupancy >= 20 {
            for _ in 0..<slots.count {
                let index = Int(seq % 64)
                if slots[index] == seq {
                    if occupancy <= 6 { break }
                    slots[index] = nil
                    occupancy -= 1
                    stream.discardedFrames &+= 1
                }
                seq &+= 1
            }
            offset = 0
        }
        // +/-0.2% accommodates independent device clocks without periodic buffer resets.
        let adjustment = max(-0.002, min(0.002, Double(occupancy - 4) * 0.0002))
        let step = 1 + adjustment
        for i in 0..<count {
            let slot = Int(seq % 64), sample = Int(offset)
            if slots[slot] == seq {
                renderedSamples &+= 1
                stream.renderedSamples &+= 1
                if stream.firstOutputMs == nil { stream.firstOutputMs = max(0, (now - stream.opened) * 1000 + Double(i)/48) }
                if stream.gapSamples > 0 {
                    stream.longestGapMs = max(stream.longestGapMs, Double(stream.gapSamples)/48)
                    stream.gapSamples = 0
                }
                lastValid = i
                let a = pcm[slot*480+sample]
                let nextSample: Float
                if sample < 479 { nextSample = pcm[slot*480+sample+1] }
                else { let next = seq &+ 1; let index = Int(next % 64); nextSample = slots[index] == next ? pcm[index*480] : a }
                output[i] = a + (nextSample-a) * Float(offset-Double(sample))
                blockPeak = max(blockPeak, abs(output[i]))
            } else if stream.firstOutputMs != nil { stream.gapSamples += 1 }
            offset += step
            if offset >= 480 {
                offset -= 480
                if slots[slot] == seq { slots[slot] = nil; occupancy -= 1 }
                else { lostFrames &+= 1; stream.concealedFrames &+= 1 }
                seq &+= 1
            }
        }
        if lastValid >= 0 { stream.lastOutputEnd = now + Double(lastValid + 1) / 48000 }
        stream.peak = max(stream.peak, blockPeak)
        stream.sessionPeak = max(stream.sessionPeak, blockPeak)
        expected = seq
        if occupancy == 0 { playing = false; offset = 0; floor = seq; expected = nil }
    }
}
