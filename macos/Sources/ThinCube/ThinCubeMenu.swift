import AppKit
import SwiftUI
import ThinCubeCore

struct ThinCubeMenu: View {
    @ObservedObject var model: DeviceModel
    @ObservedObject var presentation: AppPresentation

    var body: some View {
        VStack(spacing: 0) {
            header.padding(.bottom, 6)
            if model.pairingRequired {
                link("完成配对…", icon: "link", pane: .device)
            } else if model.bluetoothPairingHelp != nil {
                link("恢复蓝牙连接…", icon: "antenna.radiowaves.left.and.right", pane: .device)
            } else if model.connected, model.blackHole?.warning != nil || (!model.audioPrepared && !model.preparingAudio) {
                link("检查 BlackHole 音量与状态…", icon: "exclamationmark.triangle", pane: .voice)
            }
            Toggle("启用麦克风", isOn: Binding(
                get: { model.microphoneEnabled },
                set: { value in Task { await model.setMicrophoneEnabled(value) } }
            )).toggleStyle(PanelSwitch(icon: model.microphoneEnabled ? "mic" : "mic.slash"))
                .disabled(!model.canEditDeviceSettings)
            Toggle("启用扬声器", isOn: Binding(
                get: { model.speakerEnabled },
                set: { value in Task { await model.setSpeakerEnabled(value) } }
            )).toggleStyle(PanelSwitch(icon: model.speakerEnabled ? "speaker.wave.2" : "speaker.slash"))
                .disabled(!model.canEditDeviceSettings || model.status?.soundVolume == nil)
            Button { model.restoreStandardVolume() } label: {
                HStack(spacing: 8) {
                    rowIcon("arrow.counterclockwise")
                    Text(model.restoringVolume ? "正在确认…" : "恢复标准音量")
                    Spacer()
                    Text("BlackHole 100%").font(.callout).foregroundStyle(.secondary)
                }
            }
            .buttonStyle(PanelButton())
            .disabled(!model.canRestoreStandardVolume)
            .help("将 BlackHole 共享音量恢复到 0 dB（100%），所有使用它的应用都会受到影响。")
            separator
            Toggle("仅在菜单栏显示", isOn: Binding(get: { presentation.menuBarOnly }, set: { presentation.setMenuBarOnly($0) }))
                .toggleStyle(PanelSwitch(icon: "menubar.rectangle"))
            LaunchAtLoginToggle(settings: presentation.loginItemSettings) {
                presentation.showMainWindow(pane: .settings)
            }.toggleStyle(PanelSwitch(icon: "power"))
            separator
            HStack(spacing: 0) {
                Button { presentation.showMainWindow() } label: {
                    HStack(spacing: 8) { rowIcon("gearshape"); Text("详细设置…") }
                }
                Spacer()
                Button { model.shutdown(); NSApp.terminate(nil) } label: {
                    HStack(spacing: 6) { Image(systemName: "rectangle.portrait.and.arrow.right"); Text("退出") }
                }
            }.buttonStyle(PanelButton())
        }
        .font(.system(size: 13))
        .padding(10)
        .frame(width: 320)
        .fixedSize(horizontal: false, vertical: true)
        .background(MenuWindowBounds())
    }

    private var separator: some View { Divider().padding(.horizontal, 9).padding(.vertical, 5) }

    private func link(_ title: String, icon: String, pane: MainPane) -> some View {
        Button { presentation.showMainWindow(pane: pane) } label: {
            HStack(spacing: 8) {
                rowIcon(icon)
                Text(title)
                Spacer()
                Image(systemName: "chevron.right").font(.caption)
            }
        }.buttonStyle(PanelButton())
    }

    private var header: some View {
        let state = model.microphoneMenu
        let notice = model.menuNotice
        return VStack(spacing: 12) {
            HStack(spacing: 11) {
                DeviceDisplay(icon: state.icon, level: model.audioState == .playing ? model.audioMeter.level : 0)
                VStack(alignment: .leading, spacing: 5) {
                    Text(verbatim: model.name)
                        .font(.system(size: 15, weight: .semibold, design: .rounded))
                        .lineLimit(1).minimumScaleFactor(0.85).truncationMode(.middle)
                    if model.connected {
                        HStack(spacing: 4) {
                            Image(systemName: model.currentTransport == "ble" ? "antenna.radiowaves.left.and.right" : "wifi")
                                .foregroundStyle(.blue).accessibilityHidden(true)
                            Text(model.transportLabel)
                            if let source = state.source {
                                Text("·")
                                Text(source.rawValue)
                            }
                        }
                        .font(.system(size: 12)).foregroundStyle(.secondary).lineLimit(1)
                    } else {
                        Text("无线麦克风").font(.callout).foregroundStyle(.secondary)
                    }
                }
                Spacer(minLength: 0)
                if model.connected, let power = model.status?.power {
                    BatteryGauge(battery: .init(power))
                }
            }
            HStack(spacing: 8) {
                Circle().fill(state.icon.tint).frame(width: 7, height: 7)
                    .background(Circle().fill(state.icon.tint.opacity(0.16)).padding(-3))
                    .padding(.horizontal, 4).accessibilityHidden(true)
                Text(notice ?? state.outputLabel)
                    .font(.system(size: 12, weight: .medium)).fixedSize(horizontal: false, vertical: true)
                Spacer(minLength: 0)
                VoiceActionButton(model: model)
                    .buttonStyle(VoiceButtonStyle(stopping: state.action == .stop))
                    .fixedSize()
            }
            // Reserve two lines for the stop acknowledgement. Resizing a
            // MenuBarExtra can re-anchor it to a now-hidden status item.
            .frame(minHeight: 32)
        }
        .padding(13)
        .background {
            let shape = RoundedRectangle(cornerRadius: 13, style: .continuous)
            shape.fill(.background.opacity(0.52))
            shape.fill(LinearGradient(colors: [state.icon.tint.opacity(0.14), .blue.opacity(0.045)],
                                      startPoint: .topLeading, endPoint: .bottomTrailing))
            shape.strokeBorder(.primary.opacity(0.07))
        }
    }
}

// Recovery links (e.g. a BlackHole warning) can still change the menu height.
// Observe only the window hosting this menu, leaving other windows untouched.
private struct MenuWindowBounds: NSViewRepresentable {
    func makeNSView(context: Context) -> Observer { Observer() }
    func updateNSView(_ view: Observer, context: Context) {}

    final class Observer: NSView {
        private var checkPending = false

        override func viewDidMoveToWindow() {
            super.viewDidMoveToWindow()
            let center = NotificationCenter.default
            for name in [NSWindow.didMoveNotification, NSWindow.didResizeNotification,
                         NSWindow.didChangeScreenNotification, NSWindow.didBecomeKeyNotification] {
                center.removeObserver(self, name: name, object: nil)
                if let window {
                    center.addObserver(self, selector: #selector(scheduleCheck), name: name, object: window)
                }
            }
            scheduleCheck()
        }

        @objc private func scheduleCheck() {
            guard window != nil, !checkPending else { return }
            checkPending = true
            // Wait for SwiftUI to finish both resizing and repositioning.
            DispatchQueue.main.async { [weak self] in
                guard let self else { return }
                self.checkPending = false
                guard let window = self.window, window.isVisible, let screen = window.screen else { return }
                let top = screen.visibleFrame.maxY
                guard window.frame.maxY > top else { return }
                window.setFrameTopLeftPoint(NSPoint(x: window.frame.minX, y: top))
            }
        }
    }
}

extension MicrophoneMenu.Icon {
    var tint: Color {
        switch self {
        case .live: return .mint
        case .warning, .liveWarning: return .orange
        case .muted: return .red
        case .ready: return .blue
        case .offline: return .secondary
        }
    }
}

private func rowIcon(_ name: String) -> some View {
    Image(systemName: name).frame(width: 18).foregroundStyle(.secondary).accessibilityHidden(true)
}

private struct PanelSwitch: ToggleStyle {
    let icon: String
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    func makeBody(configuration: Configuration) -> some View {
        Button { configuration.isOn.toggle() } label: {
            HStack(spacing: 8) {
                rowIcon(icon)
                configuration.label
                Spacer()
                Capsule()
                    .fill(configuration.isOn ? Color.accentColor : .secondary.opacity(0.32))
                    .frame(width: 30, height: 17)
                    .overlay(alignment: configuration.isOn ? .trailing : .leading) {
                        Circle().fill(.white).frame(width: 13, height: 13)
                            .shadow(color: .black.opacity(0.2), radius: 1, y: 0.5).padding(2)
                    }
                    .animation(reduceMotion ? nil : .easeOut(duration: 0.15), value: configuration.isOn)
            }
        }
        .buttonStyle(PanelButton())
        .accessibilityRepresentation {
            Toggle(isOn: configuration.$isOn) { configuration.label }.toggleStyle(.switch)
        }
    }
}

private struct PanelButton: ButtonStyle {
    @State private var hovered = false
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .padding(.horizontal, 9).frame(height: 30)
            .contentShape(Rectangle())
            .background(RoundedRectangle(cornerRadius: 6).fill(.primary.opacity(configuration.isPressed ? 0.15 : hovered && enabled ? 0.08 : 0)))
            .opacity(enabled ? 1 : 0.5)
            .onHover { hovered = $0 }
    }
}

struct VoiceButtonStyle: ButtonStyle {
    let stopping: Bool
    var prominent = false
    @State private var hovered = false
    @Environment(\.isEnabled) private var enabled
    @Environment(\.colorScheme) private var scheme
    func makeBody(configuration: Configuration) -> some View {
        let filled = prominent && !stopping
        let color = stopping ? Color.red : filled ? .white : .blue
        HStack(spacing: 5) {
            Image(systemName: stopping ? "stop.fill" : "play.fill").font(.system(size: 10))
                .foregroundStyle(color).accessibilityHidden(true)
            configuration.label.font(.system(size: prominent ? 13 : 12, weight: .medium))
                .foregroundStyle(filled ? Color.white : .primary)
        }
        .padding(.horizontal, prominent ? 14 : 10).frame(height: prominent ? 32 : 27)
        .background(RoundedRectangle(cornerRadius: 8, style: .continuous)
            .fill(filled ? Color.blue : scheme == .dark ? .white.opacity(0.105) : .white.opacity(0.85)))
        .overlay(RoundedRectangle(cornerRadius: 8, style: .continuous)
            .strokeBorder(hovered && enabled ? color.opacity(0.55) : .primary.opacity(0.095)))
        .opacity(!enabled ? 0.45 : configuration.isPressed ? 0.65 : 1)
        .onHover { hovered = $0 }
    }
}

// A miniature of the hardware. Only the actual bridge level moves the bars.
struct DeviceDisplay: View {
    let icon: MicrophoneMenu.Icon
    let level: Double
    var inverted = false
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    var body: some View {
        VStack(spacing: 5) {
            ZStack {
                RoundedRectangle(cornerRadius: 3).fill(Color(white: 0.075))
                if icon == .live || icon == .liveWarning {
                    HStack(spacing: 1.3) {
                        ForEach([5, 11, 19, 13, 7], id: \.self) { height in
                            Capsule().fill(icon == .live ? Color(red: 0.36, green: 0.96, blue: 0.76) : .orange)
                                .frame(width: 2, height: 2 + CGFloat(height) * level)
                        }
                    }.animation(reduceMotion ? nil : .easeOut(duration: 0.105), value: level)
                } else {
                    Image(systemName: icon == .muted ? "mic.slash.fill" : icon == .warning ? "exclamationmark.triangle.fill" : "mic.fill")
                        .font(.system(size: 11)).foregroundStyle(icon == .offline ? Color.gray : icon.tint)
                        .rotationEffect(.degrees(inverted ? 180 : 0))
                }
            }
            .frame(width: 20, height: 26)
            Capsule().fill(Color(red: 0.24, green: 0.60, blue: 1)).frame(width: 12, height: 2.5)
        }
        .frame(width: 26, height: 44)
        .background(RoundedRectangle(cornerRadius: 6).fill(LinearGradient(colors: [Color(white: 0.32), Color(white: 0.18)], startPoint: .topLeading, endPoint: .bottomTrailing)))
        .overlay(RoundedRectangle(cornerRadius: 6).strokeBorder(.white.opacity(0.16)))
        .rotationEffect(.degrees(inverted ? 180 : 0))
        .shadow(color: .black.opacity(0.15), radius: 2, y: 1)
        .accessibilityHidden(true)
    }
}

struct BatteryGauge: View {
    let battery: MicrophoneMenu.Battery
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.colorScheme) private var scheme
    @State private var appeared = false

    private var tint: Color {
        guard let percent = battery.percent else { return .secondary }
        if battery.low { return .red }
        if percent <= 20 { return .orange }
        return scheme == .dark ? Color(red: 0.27, green: 0.86, blue: 0.62) : Color(red: 0.03, green: 0.60, blue: 0.37)
    }
    private var fraction: CGFloat {
        (appeared || reduceMotion) ? CGFloat(battery.percent ?? 0) / 100 : 0
    }

    var body: some View {
        VStack(alignment: .trailing, spacing: 5) {
            HStack(spacing: 5) {
                Text(battery.reading).font(.system(size: 14, weight: .semibold, design: .rounded)).monospacedDigit()
                HStack(spacing: 1) {
                    ZStack(alignment: .leading) {
                        RoundedRectangle(cornerRadius: 4).strokeBorder(tint.opacity(0.8), lineWidth: 1.2)
                            .frame(width: 31, height: 15)
                        RoundedRectangle(cornerRadius: 2)
                            .fill(tint)
                            .frame(width: 26 * fraction, height: 10)
                            .overlay {
                                if appeared && battery.canAnimateCharge && !reduceMotion {
                                    ChargingHighlight()
                                }
                            }
                            .clipShape(RoundedRectangle(cornerRadius: 2))
                            .padding(.leading, 2.5)
                            .animation(reduceMotion ? nil : .easeOut(duration: 0.55), value: fraction)
                    }
                    Capsule().fill(tint.opacity(0.85)).frame(width: 2, height: 6)
                }
            }
            HStack(spacing: 3) {
                if battery.pluggedIn {
                    Image(systemName: battery.charging ? "bolt.fill" : "powerplug.fill")
                }
                Text(battery.supply ?? (battery.low ? "低电量" : "电量"))
            }
            .font(.system(size: 11, weight: .medium))
            .foregroundStyle(battery.charging || battery.low ? tint : .secondary)
        }
        .fixedSize()
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(Text(battery.description))
        .onAppear { appeared = true }
        .onDisappear { appeared = false }
    }
}

// Keep the highlight inside the reported fill, without simulating a level increase.
private struct ChargingHighlight: View {
    var body: some View {
        TimelineView(.animation(minimumInterval: 1.0 / 24)) { context in
            let phase = context.date.timeIntervalSinceReferenceDate.truncatingRemainder(dividingBy: 2.2) / 2.2
            LinearGradient(colors: [.clear, .white.opacity(0.72), .clear], startPoint: .leading, endPoint: .trailing)
                .frame(width: 12).offset(x: phase * 56 - 28)
        }
    }
}
