import XCTest
@testable import ThinCubeCore

final class BlackHoleSettingTests: XCTestCase {
    private func status(_ rate: Double? = 48000, volume: Float? = 0.5, muted: Bool? = false,
                        alive: Bool = true) -> BlackHoleStatus {
        BlackHoleStatus(alive: alive, rate: rate, muted: muted, volume: volume, decibels: nil)
    }

    @MainActor func testNoWriteWhenReadyOrWhenRateChangeWasNotRequested() async throws {
        for manual in [false, true] {
            let result = try await BlackHoleSetting.rate.confirm(allowChange: manual, read: { self.status() },
                write: { XCTFail("Already at 48 kHz") }, pause: { XCTFail("No pending change") })
            XCTAssertEqual(result.rate, 48000)
        }
        for input in [status(44100), status(nil), status(alive: false)] {
            do {
                _ = try await BlackHoleSetting.rate.confirm(allowChange: false, read: { input },
                    write: { XCTFail("Automatic connection must not set shared rate") })
                XCTFail("Unconfirmed rate marked ready")
            } catch let error as BlackHoleSetting.Failure {
                XCTAssertEqual(error.status, input)
            }
        }
    }

    @MainActor func testManualRateWaitsForRealReadbackAndWritesOnlyOnce() async throws {
        var writes = 0, reads = 0
        let result = try await BlackHoleSetting.rate.confirm(allowChange: true, read: {
            reads += 1
            return self.status(reads < 4 ? 44100 : 48000)
        }, write: { writes += 1 }, pause: {})
        XCTAssertEqual(writes, 1)
        XCTAssertEqual(reads, 4)
        XCTAssertFalse(result.needsPreparation)
        XCTAssertEqual(result.volume, 0.5)
    }

    @MainActor func testTimeoutDisconnectAndCancellationDoNotReportSuccess() async throws {
        for setting in [BlackHoleSetting.rate, .standardVolume] {
            for mode in ["timeout", "lost", "cancelled"] {
                var writes = 0, waits = 0
                do {
                    _ = try await setting.confirm(allowChange: true, read: {
                        self.status(setting == .rate ? 44100 : 48000, alive: mode != "lost" || waits == 0)
                    }, write: { writes += 1 }, pause: {
                        waits += 1
                        if mode == "cancelled" { throw CancellationError() }
                    })
                    XCTFail("No confirmation")
                } catch is CancellationError {
                    XCTAssertEqual(mode, "cancelled")
                } catch let error as BlackHoleSetting.Failure {
                    XCTAssertEqual(error.status.alive, mode != "lost")
                }
                XCTAssertEqual(writes, 1)
                XCTAssertEqual(waits, mode == "timeout" ? 20 : 1)
            }
        }
    }

    func testVolumeRestoreIsAvailableEvenWithoutAnAttenuationWarning() {
        let quiet = BlackHoleStatus(alive: true, rate: 48000, muted: false, volume: 0.95, decibels: -3)
        XCTAssertNil(quiet.warning)
        XCTAssertTrue(quiet.canRestoreVolume)
        XCTAssertTrue(status(volume: 0).canRestoreVolume)
        for unavailable in [status(volume: 1), status(volume: nil), status(muted: true),
                            status(muted: nil), status(44100), status(alive: false)] {
            XCTAssertFalse(unavailable.canRestoreVolume)
        }
    }

    @MainActor func testRestoreNeedsExplicitActionAndDoesNotOverrideMute() async throws {
        for input in [status(volume: 0), status(), status(muted: true), status(muted: nil),
                      status(volume: nil), status(44100), status(alive: false)] {
            do {
                _ = try await BlackHoleSetting.standardVolume.confirm(allowChange: !input.canRestoreVolume,
                    read: { input }, write: { XCTFail("Must not write") })
                XCTFail("Expected refusal")
            } catch let error as BlackHoleSetting.Failure {
                XCTAssertEqual(error.status, input)
            }
        }
        for initial: Float in [0, 0.5, 0.9, 1] {
            var volume = initial, writes = 0
            let result = try await BlackHoleSetting.standardVolume.confirm(allowChange: true, read: {
                self.status(volume: volume)
            }, write: { writes += 1; volume = 1 }, pause: {})
            XCTAssertEqual(writes, initial == 1 ? 0 : 1)
            XCTAssertEqual(result.volume, 1)
            XCTAssertFalse(result.canRestoreVolume)
        }
    }
}
