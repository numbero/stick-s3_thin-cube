import SwiftUI
import ThinCubeCore

extension Color {
    static func windowColor(light: UInt32, dark: UInt32) -> Color {
        Color(nsColor: NSColor(name: nil) { appearance in
            let rgb = appearance.bestMatch(from: [.darkAqua, .aqua]) == .darkAqua ? dark : light
            return NSColor(srgbRed: CGFloat(rgb >> 16) / 255,
                           green: CGFloat((rgb >> 8) & 255) / 255,
                           blue: CGFloat(rgb & 255) / 255, alpha: 1)
        })
    }

    static let windowSurface = windowColor(light: 0xF5F5F7, dark: 0x202125)
    static let controlSurface = windowColor(light: 0xFFFFFF, dark: 0x2B2C30)
    static let outputMint = windowColor(light: 0x007A60, dark: 0x52E0B5)
    static let windowBlue = windowColor(light: 0x0066CB, dark: 0x66AFFF)
}

extension AudioRouteState {
    var color: Color {
        switch self {
        case .ready: return .outputMint
        case .offline, .preparing: return .secondary
        default: return .orange
        }
    }
}

extension DeviceModel {
    var audioRoute: AudioRouteState {
        AudioRouteState(connected: connected, preparing: preparingAudio, prepared: audioPrepared, status: blackHole)
    }
}

struct WindowSection<Content: View, Header: View>: View {
    @Environment(\.controlSize) private var size
    @ViewBuilder let content: Content
    @ViewBuilder let header: Header

    var body: some View {
        VStack(alignment: .leading, spacing: size == .small ? 3 : 6) {
            HStack(spacing: 5) { header }
                .font(.system(size: 13, weight: .semibold)).padding(.horizontal, 2)
                .frame(minHeight: 23)
            VStack(alignment: .leading, spacing: 0) { content }
                .frame(maxWidth: .infinity, alignment: .leading)
                .padding(.horizontal, 16)
                .background(Color.controlSurface, in: RoundedRectangle(cornerRadius: 12))
                .overlay(RoundedRectangle(cornerRadius: 12).strokeBorder(.primary.opacity(0.075)))
        }
    }
}

struct WindowRow<Controls: View>: View {
    @Environment(\.controlSize) private var size
    let title: String
    let icon: String
    var detail: String? = nil
    @ViewBuilder let controls: Controls

    var body: some View {
        HStack(spacing: 11) {
            Image(systemName: icon).font(.system(size: 15)).frame(width: 19)
                .foregroundStyle(.secondary).accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 2) {
                Text(title).lineLimit(1).truncationMode(.middle)
                if let detail {
                    Text(detail).font(.callout).foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            Spacer(minLength: 0)
            controls
        }
        .padding(.vertical, size == .small ? 6 : 9)
        .frame(minHeight: size == .small ? 39 : 46)
    }
}

struct WindowSidebar: View {
    @Binding var selection: MainPane
    let route: AudioRouteState
    let collapse: () -> Void
    let showRoute: () -> Void
    @State private var hovered: MainPane?

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack {
                Spacer()
                Button(action: collapse) { Image(systemName: "sidebar.left") }
                    .buttonStyle(.plain).foregroundStyle(.secondary).help("收起侧边栏")
                    .accessibilityLabel("收起侧边栏")
            }.padding(.trailing, 6).frame(height: 48)
            HStack(spacing: 7) {
                Image(nsImage: NSApp.applicationIconImage).resizable()
                    .frame(width: 42, height: 42).accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 1) {
                    Text("ThinCube").font(.system(size: 17, weight: .semibold, design: .rounded))
                    Text("无线麦克风").font(.system(size: 11)).foregroundStyle(.secondary)
                }
            }.padding(.leading, 3).padding(.top, 10).padding(.bottom, 18)
            ForEach(MainPane.allCases) { pane in
                let selected = selection == pane
                Button { selection = pane } label: {
                    HStack(spacing: 11) {
                        Image(systemName: pane.icon).font(.system(size: 15))
                            .foregroundStyle(selected ? Color.windowBlue : .secondary)
                            .frame(width: 18).accessibilityHidden(true)
                        Text(pane.title).font(.system(size: 13.5, weight: selected ? .semibold : .regular))
                        Spacer()
                    }
                    .padding(.horizontal, 11).frame(height: 36)
                    .background(selected ? Color.windowColor(light: 0xC5DCF8, dark: 0x415974)
                                : Color.primary.opacity(hovered == pane ? 0.06 : 0),
                                in: RoundedRectangle(cornerRadius: 8))
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .onHover { inside in
                    if inside { hovered = pane } else if hovered == pane { hovered = nil }
                }
                .accessibilityAddTraits(selected ? [.isSelected] : [])
            }
            Spacer(minLength: 12)
            Button(action: showRoute) {
                HStack(spacing: 8) {
                    Image(systemName: "waveform").font(.system(size: 15)).frame(width: 28, height: 28)
                        .background(.primary.opacity(0.065), in: RoundedRectangle(cornerRadius: 8))
                    VStack(alignment: .leading, spacing: 3) {
                        Text("BlackHole 2ch").font(.system(size: 12.5, weight: .medium))
                        HStack(spacing: 5) {
                            Circle().fill(route.color).frame(width: 6, height: 6)
                            Text(route.rawValue).font(.system(size: 11)).foregroundStyle(.secondary)
                        }
                    }
                    Spacer(minLength: 0)
                    Image(systemName: "chevron.right").font(.caption).foregroundStyle(.secondary)
                }
                .padding(6).contentShape(Rectangle())
            }
            .buttonStyle(.plain).help("查看 Mac 音频输入")
            .accessibilityLabel("BlackHole 2ch，" + route.rawValue + "，查看 Mac 音频输入")
        }
        .padding(.horizontal, 12).padding(.bottom, 18)
        .frame(width: 186)
        .background(LinearGradient(colors: [.windowColor(light: 0xE3E9F1, dark: 0x303239),
                                           .windowColor(light: 0xE5E8EF, dark: 0x272B33)],
                                   startPoint: .topLeading, endPoint: .bottomTrailing))
        .overlay(alignment: .trailing) { Divider() }
    }
}
