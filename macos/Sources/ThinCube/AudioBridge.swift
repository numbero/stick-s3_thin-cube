import Foundation
import AudioToolbox
import CoreAudio
import ThinCubeCore

final class AudioBridge: @unchecked Sendable {
    let buffer: JitterBuffer
    // All Core Audio lifecycle operations share this queue, including stop.
    // Cancelling an old preparation cannot race a new start or change the UI.
    private let queue = DispatchQueue(label: "ThinCube.audio.lifecycle", qos: .userInitiated)
    private var unit: AudioUnit?
    private var device = AudioDeviceID(0)
    private var listener: AudioObjectPropertyListenerBlock?
    private var observed: [(AudioObjectID, AudioObjectPropertyAddress)] = []
    private var fallback: DispatchSourceTimer?
    init(buffer: JitterBuffer) { self.buffer = buffer }
    private func check(_ status: OSStatus) throws { if status != noErr { throw ClientError.message("音频设备错误：\(status)") } }
    @MainActor private func onQueue<T: Sendable>(_ body: @escaping @Sendable (AudioBridge) throws -> T) async throws -> T {
        try Task.checkCancellation()
        return try await withCheckedThrowingContinuation { continuation in
            queue.async {
                continuation.resume(with: Result { try body(self) })
            }
        }
    }
    @MainActor @discardableResult func start(allowRateChange: Bool = false) async throws -> BlackHoleStatus {
        let id = try await onQueue { try $0.findDevice() }
        _ = try await confirm(.rate, device: id, allowChange: allowRateChange)
        return try await onQueue { bridge in
            guard bridge.device == id else { throw CancellationError() }
            try bridge.startUnit()
            let state = Self.outputStatus(id)
            guard !state.needsPreparation else {
                bridge.stopNow()
                throw ClientError.message(state.warning ?? "BlackHole 格式已经改变，请重新准备音频。")
            }
            return state
        }
    }
    @MainActor func restoreStandardVolume() async throws -> BlackHoleStatus {
        let id = try await onQueue { bridge in
            guard bridge.unit != nil else { throw ClientError.message("请先准备音频。") }
            return bridge.device
        }
        return try await confirm(.standardVolume, device: id, allowChange: true)
    }
    @MainActor private func confirm(_ setting: BlackHoleSetting, device id: AudioDeviceID,
                                    allowChange: Bool) async throws -> BlackHoleStatus {
        try await setting.confirm(allowChange: allowChange, read: {
            try await onQueue { bridge in
                guard bridge.device == id else { throw CancellationError() }
                return Self.outputStatus(id)
            }
        }, write: {
            try await onQueue { bridge in
                guard bridge.device == id, Self.isBlackHole(id) else { throw CancellationError() }
                switch setting {
                case .rate:
                    try bridge.setProperty(kAudioDevicePropertyNominalSampleRate, value: Float64(48000))
                case .standardVolume:
                    guard bridge.unit != nil, Self.outputStatus(id).canRestoreVolume else {
                        throw ClientError.message("BlackHole 状态已改变，请检查音量和静音状态。")
                    }
                    try bridge.setProperty(kAudioDevicePropertyVolumeScalar, scope: kAudioObjectPropertyScopeInput,
                                           value: Float32(1))
                }
            }
        })
    }
    private func setProperty<T>(_ selector: AudioObjectPropertySelector,
                                scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal, value: T) throws {
        var address = AudioObjectPropertyAddress(mSelector: selector, mScope: scope, mElement: kAudioObjectPropertyElementMain)
        var writable = DarwinBoolean(false)
        try check(AudioObjectIsPropertySettable(device, &address, &writable))
        guard writable.boolValue else { throw ClientError.message("BlackHole 属性只读，请检查系统声音设置。") }
        try withUnsafeBytes(of: value) {
            try check(AudioObjectSetPropertyData(device, &address, 0, nil, UInt32($0.count), $0.baseAddress!))
        }
    }
    private static func isBlackHole(_ id: AudioDeviceID) -> Bool {
        var p = AudioObjectPropertyAddress(mSelector: kAudioDevicePropertyDeviceUID, mScope: kAudioObjectPropertyScopeGlobal, mElement: kAudioObjectPropertyElementMain)
        var uid: CFString?
        var size = UInt32(MemoryLayout<CFString?>.size)
        let result = withUnsafeMutablePointer(to: &uid) { AudioObjectGetPropertyData(id, &p, 0, nil, &size, $0) }
        return result == noErr && (uid as String?) == "BlackHole2ch_UID"
    }
    private func findDevice() throws -> AudioDeviceID {
        stopNow()
        let devices = try Self.ids(AudioObjectID(kAudioObjectSystemObject), kAudioHardwarePropertyDevices)
        device = devices.first(where: Self.isBlackHole) ?? 0
        guard device != 0 else { throw ClientError.message("请先安装 BlackHole 2ch，再点击“准备音频”。") }
        return device
    }
    private func startUnit() throws {
        var desc = AudioComponentDescription(componentType: kAudioUnitType_Output, componentSubType: kAudioUnitSubType_HALOutput, componentManufacturer: kAudioUnitManufacturer_Apple, componentFlags: 0, componentFlagsMask: 0)
        guard let component = AudioComponentFindNext(nil, &desc) else { throw ClientError.message("无法加载 Core Audio") }
        var newUnit: AudioUnit?
        try check(AudioComponentInstanceNew(component, &newUnit))
        guard let audioUnit = newUnit else { throw ClientError.message("无法创建音频输出") }
        unit = audioUnit
        do {
            var off: UInt32 = 0, on: UInt32 = 1
            try check(AudioUnitSetProperty(audioUnit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Output, 0, &on, 4))
            try check(AudioUnitSetProperty(audioUnit, kAudioOutputUnitProperty_EnableIO, kAudioUnitScope_Input, 1, &off, 4))
            try check(AudioUnitSetProperty(audioUnit, kAudioOutputUnitProperty_CurrentDevice, kAudioUnitScope_Global, 0, &device, 4))
            var format = AudioStreamBasicDescription(mSampleRate: 48000, mFormatID: kAudioFormatLinearPCM, mFormatFlags: kAudioFormatFlagsNativeFloatPacked | kAudioFormatFlagIsNonInterleaved, mBytesPerPacket: 4, mFramesPerPacket: 1, mBytesPerFrame: 4, mChannelsPerFrame: 2, mBitsPerChannel: 32, mReserved: 0)
            try check(AudioUnitSetProperty(audioUnit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &format, UInt32(MemoryLayout.size(ofValue: format))))
            var callback = AURenderCallbackStruct(inputProc: { ref, _, _, _, count, io in
                guard let io else { return noErr }
                let bridge = Unmanaged<AudioBridge>.fromOpaque(ref).takeUnretainedValue()
                let buffers = UnsafeMutableAudioBufferListPointer(io)
                guard let first = buffers.first?.mData else { return noErr }
                let output = first.assumingMemoryBound(to: Float.self)
                bridge.buffer.render(into: output, count: Int(count))
                for buffer in buffers.dropFirst() { if let data = buffer.mData { memcpy(data, output, min(Int(buffer.mDataByteSize), Int(count)*4)) } }
                return noErr
            }, inputProcRefCon: Unmanaged.passUnretained(self).toOpaque())
            try check(AudioUnitSetProperty(audioUnit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &callback, UInt32(MemoryLayout.size(ofValue: callback))))
            try check(AudioUnitInitialize(audioUnit)); try check(AudioOutputUnitStart(audioUnit))
        } catch { stopNow(); throw error }
    }
    @MainActor func selectSystemInput() async throws {
        try await onQueue { try $0.selectSystemInputNow() }
    }
    // Read device properties only on the lifecycle queue, never in the HAL callback.
    @MainActor func observeOutput(_ report: @escaping @MainActor @Sendable (BlackHoleStatus) -> Void) {
        queue.async {
            guard self.unit != nil, self.listener == nil else { return }
            let device = self.device
            let refresh: @Sendable () -> Void = { [weak self] in
                guard let self, self.device == device, self.listener != nil else { return }
                let state = Self.outputStatus(device)
                DispatchQueue.main.async { report(state) }
            }
            let listener: AudioObjectPropertyListenerBlock = { _, _ in refresh() }
            self.listener = listener
            var needsPolling = false
            func observe(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector,
                         _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) {
                var address = AudioObjectPropertyAddress(mSelector: selector, mScope: scope,
                                                         mElement: kAudioObjectPropertyElementMain)
                guard AudioObjectHasProperty(object, &address),
                      AudioObjectAddPropertyListenerBlock(object, &address, self.queue, listener) == noErr else {
                    needsPolling = true
                    return
                }
                self.observed.append((object, address))
            }
            observe(AudioObjectID(kAudioObjectSystemObject), kAudioHardwarePropertyDevices)
            observe(device, kAudioDevicePropertyDeviceIsAlive)
            observe(device, kAudioDevicePropertyNominalSampleRate)
            for scope in [kAudioObjectPropertyScopeInput, kAudioObjectPropertyScopeOutput] {
                observe(device, kAudioDevicePropertyMute, scope)
                observe(device, kAudioDevicePropertyVolumeScalar, scope)
            }
            if needsPolling {
                let timer = DispatchSource.makeTimerSource(queue: self.queue)
                timer.schedule(deadline: .now() + 2, repeating: 2, leeway: .milliseconds(250))
                timer.setEventHandler(handler: refresh)
                self.fallback = timer
                timer.resume()
            }
            refresh()
        }
    }
    private static func ids(_ id: AudioObjectID, _ selector: AudioObjectPropertySelector,
                            _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) throws -> [AudioObjectID] {
        var p = AudioObjectPropertyAddress(mSelector: selector, mScope: scope, mElement: kAudioObjectPropertyElementMain)
        var size: UInt32 = 0
        let failure = ClientError.message("无法读取系统音频设备列表。")
        guard AudioObjectGetPropertyDataSize(id, &p, 0, nil, &size) == noErr else { throw failure }
        if size == 0 { return [] }
        var values = [AudioObjectID](repeating: 0, count: Int(size)/MemoryLayout<AudioObjectID>.size)
        let result = values.withUnsafeMutableBytes { AudioObjectGetPropertyData(id, &p, 0, nil, &size, $0.baseAddress!) }
        guard result == noErr else { throw failure }
        return Array(values.prefix(Int(size)/MemoryLayout<AudioObjectID>.size))
    }
    private static func read<T>(_ id: AudioObjectID, _ selector: AudioObjectPropertySelector, _ initial: T,
                                _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) -> T? {
        var address = AudioObjectPropertyAddress(mSelector: selector, mScope: scope, mElement: kAudioObjectPropertyElementMain)
        guard AudioObjectHasProperty(id, &address) else { return nil }
        var value = initial, size = UInt32(MemoryLayout<T>.size)
        let result = withUnsafeMutableBytes(of: &value) {
            AudioObjectGetPropertyData(id, &address, 0, nil, &size, $0.baseAddress!)
        }
        return result == noErr ? value : nil
    }
    // Called only while diagnostics are open. Route metadata cannot establish
    // whether these clients are actually writing non-silent audio.
    @MainActor func otherWriterCount() async -> Int? {
        guard #available(macOS 14.2, *) else { return nil }
        return try? await onQueue { bridge in
            guard bridge.unit != nil else { return nil }
            let clients = try Self.ids(AudioObjectID(kAudioObjectSystemObject), kAudioHardwarePropertyProcessObjectList)
            var count = 0
            for client in clients {
                guard Self.read(client, kAudioProcessPropertyIsRunningOutput, UInt32(0)) == 1,
                      let pid = Self.read(client, kAudioProcessPropertyPID, pid_t(0)), pid != getpid(),
                      let outputs = try? Self.ids(client, kAudioProcessPropertyDevices, kAudioObjectPropertyScopeOutput),
                      outputs.contains(bridge.device) else { continue }
                count += 1
            }
            return count
        }
    }
    static func outputStatus(_ device: AudioDeviceID) -> BlackHoleStatus {
        func master<T>(_ selector: AudioObjectPropertySelector, _ initial: T) -> T? {
            read(device, selector, initial, kAudioObjectPropertyScopeInput) ??
                read(device, selector, initial, kAudioObjectPropertyScopeOutput)
        }
        return BlackHoleStatus(alive: read(device, kAudioDevicePropertyDeviceIsAlive, UInt32(0)) == 1,
                               rate: read(device, kAudioDevicePropertyNominalSampleRate, Float64(0)),
                               muted: master(kAudioDevicePropertyMute, UInt32(0)).map { $0 != 0 },
                               volume: master(kAudioDevicePropertyVolumeScalar, Float32(0)),
                               decibels: master(kAudioDevicePropertyVolumeDecibels, Float32(0)))
    }
    private func selectSystemInputNow() throws {
        guard unit != nil, device != 0 else { throw ClientError.message("请先准备音频") }
        var p = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDefaultInputDevice, mScope: kAudioObjectPropertyScopeGlobal, mElement: kAudioObjectPropertyElementMain)
        try check(AudioObjectSetPropertyData(AudioObjectID(kAudioObjectSystemObject), &p, 0, nil, 4, &device))
    }
    @MainActor func stop() {
        queue.async { self.stopNow() }
    }
    private func stopNow() {
        fallback?.cancel()
        fallback = nil
        if let listener {
            for (object, var address) in observed {
                AudioObjectRemovePropertyListenerBlock(object, &address, queue, listener)
            }
            observed.removeAll()
            self.listener = nil
        }
        if let unit { AudioOutputUnitStop(unit); AudioUnitUninitialize(unit); AudioComponentInstanceDispose(unit) }
        unit = nil; device = 0; buffer.setSession(nil)
    }
    deinit { stopNow() }
}
