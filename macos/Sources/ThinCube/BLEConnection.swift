import CoreBluetooth
import Foundation
import ThinCubeCore

@MainActor final class BLEConnection: NSObject, ObservableObject, @preconcurrency CBCentralManagerDelegate, @preconcurrency CBPeripheralDelegate {
    static let service = CBUUID(string: "8D7A1000-6D43-4F3B-9AC8-4C7E62A8B101")
    private let controlID = CBUUID(string: "8D7A1001-6D43-4F3B-9AC8-4C7E62A8B101")
    private let audioID = CBUUID(string: "8D7A1002-6D43-4F3B-9AC8-4C7E62A8B101")
    @Published private(set) var devices: [FoundDevice] = []
    var onStatus: ((Data) -> Void)?, onAudio: ((Data) -> Void)?, onDisconnect: ((Error) -> Void)?
    var onOpeningProgress: ((String) -> Void)?
    var onAvailable: ((FoundDevice) -> Void)?
    var onRadioReady: (() -> Void)?
    var onStage: ((ConnectionTimeline.Stage) -> Void)?
    var onFailureCode: ((ConnectionTimeline.ErrorCode) -> Void)?
    private var manager: CBCentralManager!
    private var peripherals: [UUID: CBPeripheral] = [:]
    private let discoveryLifetime: TimeInterval = 8
    private let connectTimeout: TimeInterval = 12
    private var lastSeen: [String: TimeInterval] = [:]
    private var discoveryTimer: Timer?
    private var expectedDisconnects = Set<UUID>()
    private var peripheral: CBPeripheral?, control: CBCharacteristic?, audio: CBCharacteristic?
    private var opening: CheckedContinuation<Void, Error>?, openTimeout: Task<Void, Never>?
    private var advertisementAtConnect: TimeInterval?
    private var requests: [Int: CheckedContinuation<[String: Any], Error>] = [:]
    private var requestTimers: [Int: Task<Void, Never>] = [:]
    private struct Write { var parts: [Data]; var index = 0; let continuation: CheckedContinuation<Void, Error> }
    private var writes: [Write] = [], writing = false
    private var nextRequest = 0, nextMessage: UInt16 = 0
    private var controlFragments = BLEFragments(), audioFragments = BLEFragments(maximum: 348, timeout: 0.2)
    private var subscriptionRetries: [CBUUID: Task<Void, Never>] = [:]
    private var subscriptionErrors: [CBUUID: ConnectionTimeline.ErrorCode] = [:]
    private var snapshots = BLEStatusSnapshots()
    private func trace(_ text: String) {
        if ProcessInfo.processInfo.arguments.contains("--hardware-check") { print("[BLE] \(text)") }
    }
    override init() {
        super.init(); manager = CBCentralManager(delegate: self, queue: .main)
        discoveryTimer = Timer.scheduledTimer(withTimeInterval: 2, repeats: true) { [weak self] _ in
            Task { @MainActor in self?.expireDiscovery() }
        }
    }
    private func expireDiscovery() {
        let cutoff = ProcessInfo.processInfo.systemUptime - discoveryLifetime
        let expired = devices.filter { (lastSeen[$0.host] ?? -.infinity) < cutoff }
        guard !expired.isEmpty else { return }
        for device in expired {
            lastSeen.removeValue(forKey: device.host)
            if let uuid = UUID(uuidString: String(device.host.dropFirst(6))), uuid != peripheral?.identifier { peripherals.removeValue(forKey: uuid) }
        }
        devices.removeAll { expired.contains($0) }
    }
    func hasAdvertisement(for address: String, since earliest: TimeInterval) -> Bool {
        guard let seen = lastSeen[address] else { return false }
        return seen >= earliest && ProcessInfo.processInfo.systemUptime - seen <= discoveryLifetime
    }
    var audioCapable: Bool { peripheral.map { $0.maximumWriteValueLength(for: .withResponse) >= 182 } ?? false }
    var waitingForRadio: Bool {
        switch manager.state {
        case .poweredOff, .resetting, .unknown: return true
        default: return false
        }
    }
    var permissionHint: String? {
        switch manager.state {
        case .poweredOn: return nil
        case .unauthorized: return "请在系统设置 → 隐私与安全性 → 蓝牙中允许 ThinCube。"
        case .poweredOff: return "请打开 Mac 蓝牙。"
        case .unsupported: return "此 Mac 无法使用 BLE。"
        default: return "正在准备 Mac 蓝牙…"
        }
    }
    private var radioError: ClientError? {
        guard let hint = permissionHint else { return nil }
        return waitingForRadio ? .transient(hint) : .message(hint)
    }
    func centralManagerDidUpdateState(_ central: CBCentralManager) {
        if let error = radioError {
            devices = []; lastSeen.removeAll(); peripherals.removeAll()
            fail(error, notify: peripheral != nil, code: .init(domain: .bluetoothState, code: central.state.rawValue))
            expectedDisconnects.removeAll()
        } else {
            central.scanForPeripherals(withServices: [Self.service], options: [CBCentralManagerScanOptionAllowDuplicatesKey: true])
            onRadioReady?()
        }
    }
    func centralManager(_ central: CBCentralManager, didDiscover peripheral: CBPeripheral, advertisementData: [String: Any], rssi RSSI: NSNumber) {
        guard let name = advertisementData[CBAdvertisementDataLocalNameKey] as? String ?? peripheral.name, name.hasPrefix("ThinCube-") else { return }
        peripherals[peripheral.identifier] = peripheral
        let found = FoundDevice(id: name, host: "ble://" + peripheral.identifier.uuidString)
        lastSeen[found.host] = ProcessInfo.processInfo.systemUptime
        if let index = devices.firstIndex(where: { $0.id == name }) {
            if devices[index] != found {
                let previous = devices[index].host
                lastSeen.removeValue(forKey: previous)
                if let uuid = UUID(uuidString: String(previous.dropFirst(6))), uuid != self.peripheral?.identifier { peripherals.removeValue(forKey: uuid) }
                devices[index] = found
            }
        } else { devices.append(found) }
        // An unchanged address still proves that a rebooted/sleeping device is back.
        onAvailable?(found)
    }
    func open(_ address: String) async throws {
        close()
        for _ in 0..<20 {
            if manager.state != .unknown && manager.state != .resetting { break }
            try await Task.sleep(nanoseconds: 100_000_000)
        }
        if let error = radioError {
            onFailureCode?(.init(domain: .bluetoothState, code: manager.state.rawValue))
            throw error
        }
        guard let uuid = UUID(uuidString: String(address.dropFirst(6))),
              let found = peripherals[uuid] ?? manager.retrievePeripherals(withIdentifiers: [uuid]).first else { throw ClientError.transient("尚未发现 BLE 设备，请稍候或长按设备 B 切到 BLE。") }
        peripheral = found; found.delegate = self
        try await withCheckedThrowingContinuation { continuation in
            let cutoff = ProcessInfo.processInfo.systemUptime - discoveryLifetime
            advertisementAtConnect = lastSeen[address].flatMap { $0 >= cutoff ? $0 : nil }
            opening = continuation; onStage?(.connectRequested); manager.connect(found, options: nil)
            let timeout = connectTimeout
            openTimeout = Task { [weak self] in
                do { try await Task.sleep(nanoseconds: UInt64(timeout * 1_000_000_000)) } catch { return }
                guard let self else { return }
                self.fail(self.openingTimeoutFailure(), notify: false)
            }
        }
    }
    func centralManager(_ central: CBCentralManager, didConnect peripheral: CBPeripheral) {
        trace("connected")
        guard peripheral == self.peripheral else { return }
        onStage?(.channel)
        openTimeout?.cancel()
        onOpeningProgress?("正在建立加密蓝牙信道；若 macOS 弹出配对请求，请点击“配对”。已有配对通常自动完成。")
        openTimeout = Task { [weak self] in
            do { try await Task.sleep(nanoseconds: 90_000_000_000) } catch { return }
            guard let self else { return }
            let code = self.subscriptionErrors[self.controlID] ?? self.subscriptionErrors[self.audioID]
            self.fail(ClientError.message("蓝牙信道未就绪。请完成 macOS 配对确认后点击“连接”重试。"), notify: false, code: code)
        }
        peripheral.discoverServices([Self.service])
    }
    func centralManager(_ central: CBCentralManager, didFailToConnect peripheral: CBPeripheral, error: Error?) {
        guard peripheral == self.peripheral else { return }; fail(error ?? ClientError.transient("BLE 连接失败"), notify: false)
    }
    func centralManager(_ central: CBCentralManager, didDisconnectPeripheral peripheral: CBPeripheral, error: Error?) {
        if expectedDisconnects.remove(peripheral.identifier) != nil { return }
        guard peripheral == self.peripheral else { return }; fail(error ?? ClientError.transient("蓝牙连接已中断，正在重新查找设备。"), notify: true)
    }
    func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        guard peripheral == self.peripheral else { return }
        if let error { fail(error, notify: false); return }
        guard let service = peripheral.services?.first(where: { $0.uuid == Self.service }) else { fail(ClientError.message("BLE 服务不兼容"), notify: false); return }
        onStage?(.services)
        peripheral.discoverCharacteristics([controlID, audioID], for: service)
    }
    func peripheral(_ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?) {
        guard peripheral == self.peripheral else { return }
        if let error { fail(error, notify: false); return }
        control = service.characteristics?.first { $0.uuid == controlID }; audio = service.characteristics?.first { $0.uuid == audioID }
        guard let control, let audio else { fail(ClientError.message("BLE 特征不完整"), notify: false); return }
        onStage?(.characteristics)
        peripheral.setNotifyValue(true, for: control); peripheral.setNotifyValue(true, for: audio)
    }
    func peripheral(_ peripheral: CBPeripheral, didUpdateNotificationStateFor characteristic: CBCharacteristic, error: Error?) {
        guard peripheral == self.peripheral else { return }
        if let error {
            let value = error as NSError
            if opening != nil, value.domain == CBATTErrorDomain,
               [CBATTError.insufficientAuthentication.rawValue, CBATTError.insufficientEncryption.rawValue].contains(value.code) {
                // macOS can return an ATT error before automatic encryption
                // finishes. Retry within the existing bounded opening timeout.
                subscriptionErrors[characteristic.uuid] = .init(domain: .bluetoothATT, code: value.code)
                subscriptionRetries[characteristic.uuid]?.cancel()
                subscriptionRetries[characteristic.uuid] = Task { [weak self] in
                    do { try await Task.sleep(nanoseconds: 500_000_000) } catch { return }
                    guard let self, self.peripheral == peripheral, self.opening != nil else { return }
                    self.subscriptionRetries.removeValue(forKey: characteristic.uuid)
                    peripheral.setNotifyValue(true, for: characteristic)
                }
                return
            }
            fail(error, notify: false); return
        }
        subscriptionErrors.removeValue(forKey: characteristic.uuid)
        subscriptionRetries.removeValue(forKey: characteristic.uuid)?.cancel()
        if characteristic.isNotifying { onStage?(characteristic.uuid == controlID ? .controlSubscribed : .audioSubscribed) }
        trace("subscribe \(characteristic.uuid == controlID ? "control" : "audio") enabled=\(characteristic.isNotifying)")
        if control?.isNotifying == true && audio?.isNotifying == true {
            openTimeout?.cancel(); openTimeout = nil; opening?.resume(); opening = nil
        }
    }
    func peripheral(_ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?) {
        guard peripheral == self.peripheral, error == nil, let bytes = characteristic.value else { return }
        let now = ProcessInfo.processInfo.systemUptime
        if characteristic.uuid == audioID {
            if let data = audioFragments.accept(bytes, now: now) { onAudio?(data) }; return
        }
        if bytes.count >= 8 {
            let b = [UInt8](bytes.prefix(8))
            trace("control fragment bytes=\(bytes.count) id=\(Int(b[2])*256+Int(b[3])) offset=\(Int(b[4])*256+Int(b[5])) total=\(Int(b[6])*256+Int(b[7]))")
        }
        guard let frame = controlFragments.accept(bytes, now: now), let data = snapshots.accept(frame),
              let value = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return }
        if let rid = value["rid"] as? Int, let continuation = requests.removeValue(forKey: rid) {
            requestTimers.removeValue(forKey: rid)?.cancel()
            if let error = value["error"] as? String { continuation.resume(throwing: ClientError.http(error == "pairing_required" ? 401 : 400, error)) }
            else { continuation.resume(returning: value) }
        }
        if value["epoch"] != nil { onStatus?(data) }
    }
    func exchange(_ value: [String: Any]) async throws -> [String: Any] {
        nextRequest += 1; let rid = nextRequest; var body = value; body["rid"] = rid
        trace("exchange op=\(value["op"] as? String ?? "") rid=\(rid)")
        return try await withCheckedThrowingContinuation { continuation in
            requests[rid] = continuation
            requestTimers[rid] = Task { [weak self] in
                do { try await Task.sleep(nanoseconds: 10_000_000_000) } catch { return }
                self?.requests.removeValue(forKey: rid)?.resume(throwing: ClientError.transient("BLE 请求超时")); self?.requestTimers.removeValue(forKey: rid)
            }
            Task { [weak self] in
                guard let self, self.requests[rid] != nil else { return }
                do { try await self.send(body) }
                catch { self.requests.removeValue(forKey: rid)?.resume(throwing: error); self.requestTimers.removeValue(forKey: rid)?.cancel() }
            }
        }
    }
    func send(_ value: [String: Any]) async throws {
        guard let peripheral, control != nil else { throw ClientError.message("BLE 尚未连接") }
        guard writes.count < 16 else { throw ClientError.message("BLE 控制队列繁忙") }
        let data = try JSONSerialization.data(withJSONObject: value); nextMessage &+= 1
        let parts = BLEFragments.split(data, id: nextMessage, valueLength: min(512, peripheral.maximumWriteValueLength(for: .withResponse)))
        guard !parts.isEmpty else { throw ClientError.message("BLE 消息过长") }
        try await withCheckedThrowingContinuation { continuation in writes.append(Write(parts: parts, continuation: continuation)); pump() }
    }
    private func pump() {
        guard !writing, let peripheral, let control, let job = writes.first else { return }
        writing = true; peripheral.writeValue(job.parts[job.index], for: control, type: .withResponse)
    }
    func peripheral(_ peripheral: CBPeripheral, didWriteValueFor characteristic: CBCharacteristic, error: Error?) {
        guard peripheral == self.peripheral, characteristic.uuid == controlID, !writes.isEmpty else { return }
        writing = false
        if let error { let job = writes.removeFirst(); job.continuation.resume(throwing: error) }
        else { writes[0].index += 1; if writes[0].index == writes[0].parts.count { writes.removeFirst().continuation.resume() } }
        pump()
    }
    private func fail(_ error: Error, notify: Bool, code: ConnectionTimeline.ErrorCode? = nil) {
        trace("failed: \(error.localizedDescription)")
        if peripheral != nil, let code = code ?? ConnectionTimeline.ErrorCode(error) { onFailureCode?(code) }
        let callback = notify ? onDisconnect : nil
        let reported = connectionError(error)
        close(error: reported); callback?(reported)
    }
    private func connectionError(_ error: Error) -> Error {
        if waitingForRadio, let unavailable = radioError { return unavailable }
        let value = error as NSError
        if value.domain == CBErrorDomain {
            if value.code == CBError.peerRemovedPairingInformation.rawValue {
                return BLEPairingRecovery.Failure.pairingInformationRemoved
            }
            if value.code == CBError.operationCancelled.rawValue {
                return ClientError.message("蓝牙连接已取消；需要连接时请再次点击“连接”。")
            }
            if opening != nil, [CBError.connectionTimeout.rawValue, CBError.encryptionTimedOut.rawValue].contains(value.code) {
                return openingTimeoutFailure()
            }
            if value.code == CBError.encryptionTimedOut.rawValue {
                return ClientError.transient("蓝牙连接暂未完成，正在等待设备重连。")
            }
        }
        if value.domain == CBATTErrorDomain,
           [CBATTError.insufficientAuthentication.rawValue, CBATTError.insufficientEncryption.rawValue].contains(value.code) {
            return ClientError.transient("蓝牙链路加密尚未就绪，正在等待设备重连。")
        }
        return error
    }
    private func openingTimeoutFailure() -> BLEPairingRecovery.Failure {
        guard let peripheral else { return .openingTimedOut(recentAdvertisement: nil) }
        let address = "ble://" + peripheral.identifier.uuidString
        let now = ProcessInfo.processInfo.systemUptime
        if let seen = lastSeen[address], now - seen <= discoveryLifetime {
            return .openingTimedOut(recentAdvertisement: seen)
        }
        // The controller may suspend scan callbacks while it tries to connect.
        let initial = advertisementAtConnect.flatMap { now - $0 <= connectTimeout + discoveryLifetime ? $0 : nil }
        return .openingTimedOut(recentAdvertisement: initial)
    }
    func close(error: Error = CancellationError()) {
        if let peripheral {
            self.peripheral = nil; peripheral.delegate = nil
            if peripheral.state != .disconnected { expectedDisconnects.insert(peripheral.identifier); manager.cancelPeripheralConnection(peripheral) }
        }
        control = nil; audio = nil; writing = false; controlFragments.reset(); audioFragments.reset(); snapshots.reset()
        for retry in subscriptionRetries.values { retry.cancel() }; subscriptionRetries.removeAll()
        subscriptionErrors.removeAll()
        advertisementAtConnect = nil
        openTimeout?.cancel(); openTimeout = nil; opening?.resume(throwing: error); opening = nil
        let pending = requests; requests.removeAll(); for value in pending.values { value.resume(throwing: error) }
        for timer in requestTimers.values { timer.cancel() }; requestTimers.removeAll()
        let jobs = writes; writes.removeAll(); for job in jobs { job.continuation.resume(throwing: error) }
    }
}
