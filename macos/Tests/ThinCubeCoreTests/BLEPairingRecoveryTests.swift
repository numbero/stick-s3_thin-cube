import XCTest
@testable import ThinCubeCore

final class BLEPairingRecoveryTests: XCTestCase {
    private let host = "ble://selected-device"

    func testReportedPairingLossNeedsActionImmediately() {
        var recovery = BLEPairingRecovery()
        XCTAssertEqual(recovery.record(.pairingInformationRemoved, host: host, now: 1), .confirmed)
    }

    func testThreeTimeoutsWithFreshAdvertisementsSuggestPairingRecovery() {
        var recovery = BLEPairingRecovery()
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 11), host: host, now: 12))
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 28), host: host, now: 29))
        XCTAssertEqual(recovery.record(.openingTimedOut(recentAdvertisement: 46), host: host, now: 47), .suspected)
    }

    func testOfflineTimeoutBreaksTheSequenceAndNeverSuggestsPairingRecovery() {
        var recovery = BLEPairingRecovery()
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 0), host: host, now: 1))
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 1), host: host, now: 2))
        for time in 3...10 {
            XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: nil), host: host, now: Double(time)))
        }
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 10), host: host, now: 11))
    }

    func testRetriesCannotCountTheSameAdvertisementMoreThanOnce() {
        var recovery = BLEPairingRecovery()
        let timeout = BLEPairingRecovery.Failure.openingTimedOut(recentAdvertisement: 10)
        for time in 11...17 {
            XCTAssertNil(recovery.record(timeout, host: host, now: Double(time)))
        }
    }

    func testTimeoutsFromAnotherEndpointOrAnOldFailureWindowDoNotAccumulate() {
        var recovery = BLEPairingRecovery()
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 0), host: host, now: 1))
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 1), host: "ble://other-device", now: 2))
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 2), host: host, now: 3))
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 84), host: host, now: 85))
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 93), host: host, now: 94))
    }

    func testSuccessfulLinkOrManualRetryDiscardsPreviousTimeouts() {
        var recovery = BLEPairingRecovery()
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 11), host: host, now: 12))
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 28), host: host, now: 29))
        recovery.reset()
        XCTAssertNil(recovery.record(.openingTimedOut(recentAdvertisement: 46), host: host, now: 47))
    }
}
