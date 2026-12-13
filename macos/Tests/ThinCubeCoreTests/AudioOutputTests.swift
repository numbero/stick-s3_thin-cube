import XCTest
@testable import ThinCubeCore

final class AudioOutputTests: XCTestCase {
    private let id = String(repeating: "ab", count: 16)
    private let buffer = JitterBuffer()
    private var output = [Float](repeating: 0, count: 480)
    private var meter = AudioMeter()

    override func setUp() {
        buffer.setSession(id, at: 0)
    }
    private func send(_ sequence: Int, _ level: Float = 0.25) {
        buffer.accept(AudioFrame(session: Data(hex: id)!, sequence: UInt32(sequence),
                                 samples: [Float](repeating: level, count: 480)))
    }
    private func render(_ tick: Int) {
        buffer.render(into: &output, count: 480, at: Double(tick)/100)
    }
    @discardableResult private func sample(_ time: Double) throws -> JitterBuffer.Session {
        let snapshot = try XCTUnwrap(buffer.takeSessionSnapshot(at: time))
        meter.update(snapshot, at: time)
        return snapshot
    }

    func testMeterUsesRenderedPeakInsteadOfMostRecentReceivedFrame() throws {
        send(2, -1); send(3); send(4)
        render(0)
        XCTAssertNil(try sample(0).firstOutputMs)
        XCTAssertEqual(meter.phase, .preparing)
        XCTAssertEqual(meter.level, 0)
        send(5, 0.02)
        render(1); render(2)
        let snapshot = try sample(0.03)
        XCTAssertEqual(snapshot.firstSequence, 2)
        XCTAssertEqual(snapshot.firstOutputMs, 10)
        XCTAssertEqual(snapshot.initialWait, 480)
        XCTAssertEqual(meter.phase, .playing)
        XCTAssertEqual(meter.level, 1)
        XCTAssertTrue(meter.high)
        render(3)
        XCTAssertEqual(try sample(0.04).sessionPeak, 1)
        XCTAssertEqual(try XCTUnwrap(meter.dBFS), -12.04, accuracy: 0.01)
        XCTAssertTrue(meter.high)
    }

    func testSilentSamplesAreHealthyAndCallbackStallIsNot() throws {
        for i in 0..<50 {
            send(i, 0); render(i)
        }
        try sample(0.5)
        XCTAssertEqual(meter.phase, .playing)
        XCTAssertEqual(meter.level, 0)
        XCTAssertFalse(meter.low)
        send(50)
        XCTAssertEqual(try sample(0.73).longestGapMs, 230, accuracy: 0.01)
        XCTAssertEqual(meter.phase, .interrupted)
        XCTAssertTrue(meter.levels.isEmpty)
        render(75)
        XCTAssertEqual(try sample(0.76).longestGapMs, 250, accuracy: 0.01)
        XCTAssertEqual(meter.phase, .playing)
    }

    func testOutputTraceAdvancesAcrossSilenceAndResetsOnStop() throws {
        for tick in 0..<80 {
            send(tick, tick < 50 ? 0.25 : 0)
            render(tick)
            try sample(Double(tick) / 100)
        }
        XCTAssertEqual(meter.levels.count, AudioMeter.historyLimit)
        XCTAssertEqual(try XCTUnwrap(meter.levels.first), 0.7993, accuracy: 0.001)
        XCTAssertEqual(Array(meter.levels.suffix(10)), Array(repeating: 0.0, count: 10))
        buffer.setSession(nil, at: 0.81)
        try sample(0.82)
        XCTAssertTrue(meter.levels.isEmpty)
    }

    func testRouteStateDoesNotReportStaleOrSilentOutputAsReady() {
        func route(connected: Bool = true, preparing: Bool = false, prepared: Bool = true,
                   muted: Bool = false, volume: Float = 1, rate: Double = 48000, db: Float = 0) -> AudioRouteState {
            AudioRouteState(connected: connected, preparing: preparing, prepared: prepared,
                status: BlackHoleStatus(alive: true, rate: rate, muted: muted, volume: volume, decibels: db))
        }
        XCTAssertEqual(route(), .ready)
        XCTAssertEqual(route(connected: false), .offline)
        XCTAssertEqual(route(preparing: true), .preparing)
        XCTAssertEqual(route(prepared: false), .unavailable)
        XCTAssertEqual(route(rate: 44100), .unavailable)
        XCTAssertEqual(route(muted: true, volume: 0), .muted)
        XCTAssertEqual(route(volume: 0), .zero)
        XCTAssertEqual(route(volume: 0.4, db: -18), .attenuated)
        XCTAssertEqual(AudioRouteState(connected: true, preparing: false, prepared: true, status: nil), .unavailable)
    }

    func testDelayedFirstFrameAndRecoveryWithoutUnmutingOldAudio() throws {
        try sample(0.15)
        XCTAssertEqual(meter.phase, .preparing)
        try sample(0.21)
        XCTAssertEqual(meter.phase, .interrupted)
        for i in 0..<4 { send(i) }
        render(25)
        XCTAssertEqual(try sample(0.26).firstOutputMs, 250)
        XCTAssertEqual(meter.phase, .playing)
        buffer.setSession(nil, at: 0.27)
        send(4); render(28)
        let end = try sample(0.29)
        XCTAssertFalse(end.active)
        XCTAssertEqual(end.queuedAtEnd, 3)
        XCTAssertEqual(end.renderedSamples, 480)
        XCTAssertEqual(meter.level, 0)
        XCTAssertTrue(output.allSatisfy { $0 == 0 })
        XCTAssertFalse(buffer.setSession(nil, at: 5))
        XCTAssertEqual(try sample(5).queuedAtEnd, 3)
        buffer.setSession(String(repeating: "cd", count: 16), at: 6)
        send(5)
        let fresh = try sample(6)
        XCTAssertEqual(fresh.receivedFrames, 0)
        XCTAssertNil(fresh.firstSequence)
        XCTAssertEqual(fresh.sessionPeak, 0)
        XCTAssertEqual(buffer.statistics().receivedFrames, 4)
    }

    func testBufferExhaustionAppearsEvenWithZeroConcealment() throws {
        // Two decoded frames per BLE packet. Drop five packets in the middle.
        for tick in 0..<100 {
            if tick % 2 == 1 && !(40..<50).contains(tick) { send(tick-1); send(tick) }
            render(tick)
        }
        let session = try sample(1)
        XCTAssertEqual(session.receivedFrames, 90)
        XCTAssertEqual(session.concealedFrames, 0)
        XCTAssertEqual(session.initialWait, 3 * 480)
        XCTAssertGreaterThan(session.rebufferWait, 0)
        XCTAssertEqual(session.longestGapMs, 100, accuracy: 1)
        XCTAssertEqual(meter.phase, .playing)
    }

    func testShortGapIsNotCountedAgainAsRebuffering() throws {
        for i in [0, 1, 3, 4, 5, 6] { send(i) }
        for i in 0..<5 { render(i) }
        let session = try sample(0.05)
        XCTAssertEqual(session.concealedFrames, 1)
        XCTAssertEqual(session.longestGapMs, 10, accuracy: 0.1)
        XCTAssertEqual(session.rebufferWait, 0)
    }

    func testLateBurstTrimsOnlyStaleFramesAndRejectsReplay() throws {
        for i in 0..<4 { send(i) }
        render(0)
        for i in 4..<49 { send(i, i < 43 ? -0.5 : 0.5) }
        render(46)
        XCTAssertEqual(output.first, 0.5)
        let resumed = try sample(0.47)
        XCTAssertEqual(resumed.maxQueuedFrames, 48)
        XCTAssertEqual(resumed.discardedFrames, 42)
        XCTAssertEqual(resumed.concealedFrames, 0)
        XCTAssertEqual(resumed.longestCallbackMs, 460, accuracy: 0.1)
        send(42, -1)
        render(47)
        XCTAssertEqual(try sample(0.48).receivedFrames, 49)
        XCTAssertTrue(output.allSatisfy { $0 > 0 })
        buffer.setSession(nil, at: 0.49)
        render(49)
        XCTAssertTrue(output.allSatisfy { $0 == 0 })
        buffer.setSession(id, at: 0.5)
        XCTAssertEqual(try sample(0.51).discardedFrames, 0)
    }

    func testNormalBurstsAndSparseLossDoNotTriggerTrimming() throws {
        for i in 0..<19 { send(i, i == 0 ? 0.5 : 0.25) }
        render(0)
        XCTAssertEqual(output.first, 0.5)
        XCTAssertEqual(try sample(0.01).discardedFrames, 0)
        buffer.flush()
        for i in [20, 21, 22, 60] { send(i) }
        render(1)
        XCTAssertEqual(output.first, 0.25)
        XCTAssertEqual(try sample(0.02).discardedFrames, 0)
    }

    func testTrimmingWraparoundAndOutOfOrderFrames() throws {
        let first = UInt32.max - 10
        for index in [1, 0] + Array(2...19) {
            buffer.accept(AudioFrame(session: Data(hex: id)!, sequence: first &+ UInt32(index),
                                     samples: [Float](repeating: Float(index) / 32, count: 480)))
        }
        render(0)
        XCTAssertEqual(output.first, 14.0 / 32)
        XCTAssertEqual(try sample(0.01).discardedFrames, 14)
    }

    func testDistinguishesArrivalPauseFromCallbackPauseAndSimultaneousStalls() throws {
        for i in 0..<4 {
            buffer.accept(AudioFrame(session: Data(hex: id)!, sequence: UInt32(i),
                                     samples: [Float](repeating: 0, count: 480)), at: 0)
        }
        for tick in 0...30 { render(tick) }
        let noInput = try sample(0.31)
        XCTAssertEqual(noInput.interruption(at: 0.31), "Mac 未收到新的有效音频帧")
        XCTAssertEqual(noInput.longestArrivalMs, 310, accuracy: 0.1)
        XCTAssertEqual(noInput.longestCallbackMs, 10, accuracy: 0.1)
        XCTAssertEqual(try sample(0.55).interruption(at: 0.55), "收帧和音频回调均已停顿")
        for i in 4..<8 {
            buffer.accept(AudioFrame(session: Data(hex: id)!, sequence: UInt32(i),
                                     samples: [Float](repeating: 0, count: 480)), at: 0.56)
        }
        let noOutput = try sample(0.57)
        XCTAssertEqual(noOutput.interruption(at: 0.57), "仍在收帧，Mac 音频回调停顿")
        XCTAssertEqual(noOutput.longestCallbackMs, 270, accuracy: 0.1)
        render(58)
        XCTAssertNil(try sample(0.59).interruption(at: 0.59))
    }

    func testLowLevelRequiresSustainedSignalAndClearsOnSilence() throws {
        for i in 0..<130 {
            send(i, 0.01); render(i)
            if i % 10 == 9 { try sample(Double(i+1)/100) }
            if i == 59 { XCTAssertFalse(meter.low) }
        }
        XCTAssertTrue(meter.low)
        for i in 130..<150 { send(i, 0); render(i) }
        try sample(1.5)
        try sample(1.51)
        XCTAssertFalse(meter.low)
        XCTAssertEqual(meter.phase, .playing)
    }

    func testBlackHoleHealthAndWarnings() {
        func status(_ volume: Float?, _ db: Float?, mute: Bool = false, rate: Double? = 48000,
                    alive: Bool = true) -> BlackHoleStatus {
            BlackHoleStatus(alive: alive, rate: rate, muted: mute, volume: volume, decibels: db)
        }
        XCTAssertNil(status(1, 0).warning)
        XCTAssertNil(status(nil, nil).warning)
        XCTAssertEqual(status(0, -64, mute: true).warning, "BlackHole 已静音")
        XCTAssertEqual(status(0, -64).warning, "BlackHole 音量为零")
        XCTAssertTrue(status(1, 0, mute: true).silenced)
        XCTAssertTrue(status(0.5, -32).warning?.contains("32 dB") == true)
        XCTAssertFalse(status(0.5, -32).silenced)
        XCTAssertFalse(status(0, -64).needsPreparation)
        XCTAssertTrue(status(1, 0, rate: 44100).needsPreparation)
        XCTAssertTrue(status(nil, nil, rate: nil).needsPreparation)
        XCTAssertTrue(status(1, 0, alive: false).needsPreparation)
    }
}
