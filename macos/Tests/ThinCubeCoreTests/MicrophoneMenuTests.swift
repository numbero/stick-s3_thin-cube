import XCTest
@testable import ThinCubeCore

final class MicrophoneMenuTests: XCTestCase {
    private func menu(_ output: MicrophoneMenu.Output, _ source: MicrophoneMenu.Source? = nil,
                      allowed: Bool = true, starting: Bool = false, warning: Bool = false) -> MicrophoneMenu {
        MicrophoneMenu(output: output, source: source, allowed: allowed, starting: starting, warning: warning)
    }

    func testDisconnectedAndMutedDiscardStaleSessionIndicators() {
        let offline = menu(.offline, .manual, warning: true)
        XCTAssertEqual(offline.icon, .offline)
        XCTAssertEqual(offline.action, .start)
        XCTAssertEqual(offline.detail, "设备未连接")
        let muted = menu(.muted, .inverted, warning: true)
        XCTAssertEqual(muted.icon, .muted)
        XCTAssertEqual(muted.detail, "麦克风已关闭")
        XCTAssertEqual(menu(.idle, allowed: false).detail, "未允许向 Mac 传音")
        XCTAssertEqual(menu(.idle).icon, .ready)
        XCTAssertEqual(menu(.idle).action, .start)
    }

    func testIndicateActualSourceBeforeAndAfterFirstRender() {
        let preparing = menu(.preparing, .inverted)
        XCTAssertEqual(preparing.icon, .live)
        XCTAssertEqual(preparing.detail, "倒立传音 · 准备中")
        XCTAssertEqual(preparing.action, .stop)
        XCTAssertEqual(menu(.preparing).icon, .ready)
        XCTAssertEqual(menu(.playing, .inverted).detail, "倒立传音 · 正在输出")
        let manual = menu(.playing, .manual)
        XCTAssertEqual(manual.icon, .live)
        XCTAssertEqual(manual.detail, "手动持续传音 · 正在输出")
        XCTAssertEqual(manual.action, .stop)
    }

    func testOutputProblemNeverHidesTransmitterOrStopAction() {
        for state in [MicrophoneMenu.Output.silenced, .interrupted, .unavailable] {
            XCTAssertEqual(menu(state).icon, .warning)
            let active = menu(state, .manual)
            XCTAssertEqual(active.icon, .liveWarning)
            XCTAssertEqual(active.action, .stop)
            XCTAssertTrue(active.detail.contains(state.rawValue))
        }
        XCTAssertEqual(menu(.playing, .inverted, warning: true).icon, .liveWarning)
        XCTAssertEqual(menu(.idle, warning: true).icon, .warning)
        let stopped = menu(.stopped, .inverted)
        XCTAssertEqual(stopped.action, .stop)
        XCTAssertEqual(stopped.icon, .liveWarning)
        XCTAssertTrue(stopped.detail.contains("等待设备确认"))
    }

    func testUnconfirmedManualStartCanBeStoppedWithoutClaimingTransmission() {
        let pending = menu(.preparing, starting: true)
        XCTAssertEqual(pending.icon, .ready)
        XCTAssertEqual(pending.action, .stop)
        XCTAssertTrue(pending.detail.contains("正在请求"))
    }

    func testPowerUsesDisplayReadingAndOnlyReportsConfirmedCharging() throws {
        func battery(_ percent: Int, usb: Bool = false, known: Bool = true,
                   charging: Bool = false, low: Bool = false) throws -> MicrophoneMenu.Battery {
            let fields: [String: Any] = ["boot": 7, "ms": 1000, "rawMv": 3890, "medianMv": 3890,
                "filteredMv": 3890, "percent": percent, "otaPercent": 65, "source": usb ? 1 : 0,
                "vinMv": usb ? 5000 : 0, "charging": charging, "chargeKnown": known, "low": low,
                "cutoffMv": 2500, "failures": 0]
            let power = try JSONDecoder().decode(PowerTelemetry.self, from: JSONSerialization.data(withJSONObject: fields))
            return MicrophoneMenu.Battery(power)
        }
        XCTAssertEqual(try battery(82).description, "电量 82%")
        XCTAssertEqual(try battery(0, low: true).description, "低电量 0%")
        XCTAssertEqual(try battery(-1).reading, "--%")
        XCTAssertEqual(try battery(101).reading, "--%")
        let active = try battery(82, usb: true, charging: true)
        XCTAssertEqual(active.description, "电量 82% · 充电中")
        XCTAssertTrue(active.canAnimateCharge)
        XCTAssertEqual(try battery(82, usb: true, known: false, charging: true).description, "电量 82% · USB 供电")
        XCTAssertEqual(try battery(100, usb: true).description, "电量 100% · USB 供电")
        for state in try [battery(76, usb: true), battery(76, usb: true, known: false, charging: true),
                          battery(50, charging: true), battery(100, usb: true, charging: true),
                          battery(-1, usb: true, charging: true), battery(0, usb: true, charging: true)] {
            XCTAssertFalse(state.canAnimateCharge)
        }
    }

    func testPanelSeparatesConnectionSourceFromOutputState() {
        let active = menu(.playing, .manual)
        XCTAssertEqual(active.source, .manual)
        XCTAssertEqual(active.outputLabel, "正在输出")
        XCTAssertEqual(menu(.interrupted, .inverted).source, .inverted)
        for state in [MicrophoneMenu.Output.muted, .offline, .stopped] {
            XCTAssertNil(menu(state, .manual).source)
        }
    }
}
