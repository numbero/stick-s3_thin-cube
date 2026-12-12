import AppKit
import ThinCubeCore

enum MenuBarIcon {
    // Preserve the 18 pt device silhouette and let macOS tint the whole template.
    // Cache by state so a changing audio level never redraws the indicator.
    private static let images: [MicrophoneMenu.Icon: NSImage] = {
        let base = Bundle.main.url(forResource: "MenuBarIconTemplate", withExtension: "pdf")
            .flatMap { NSImage(contentsOf: $0) }
            ?? NSImage(systemSymbolName: "mic", accessibilityDescription: "ThinCube")
            ?? NSImage(size: NSSize(width: 18, height: 18))
        return Dictionary(uniqueKeysWithValues: MicrophoneMenu.Icon.allCases.map { ($0, make($0, base: base)) })
    }()

    static func image(for icon: MicrophoneMenu.Icon) -> NSImage { images[icon]! }

    static func make(_ icon: MicrophoneMenu.Icon, base: NSImage) -> NSImage {
        let image = NSImage(size: NSSize(width: 18, height: 18), flipped: false) { rect in
            base.draw(in: rect, from: .zero, operation: .sourceOver, fraction: icon == .offline ? 0.45 : 1)
            guard let context = NSGraphicsContext.current?.cgContext else { return false }
            context.saveGState()
            defer { context.restoreGState() }
            context.setStrokeColor(NSColor.black.cgColor)
            context.setFillColor(NSColor.black.cgColor)
            context.setLineCap(.round)
            context.setLineJoin(.round)
            if icon == .live || icon == .liveWarning {
                context.setLineWidth(1.25)
                for side: CGFloat in [-1, 1] {
                    for (x, height): (CGFloat, CGFloat) in [(5.7, 2.4), (7.1, 4.4)] {
                        context.move(to: CGPoint(x: 9 + side * x, y: 9 - height))
                        context.addQuadCurve(to: CGPoint(x: 9 + side * x, y: 9 + height),
                                             control: CGPoint(x: 9 + side * (x + height * 0.55), y: 9))
                    }
                }
                context.strokePath()
            }
            if icon == .muted {
                let slash = [CGPoint(x: 2, y: 16), CGPoint(x: 16, y: 2)]
                context.setBlendMode(.clear)
                context.setLineWidth(4)
                context.strokeLineSegments(between: slash)
                context.setBlendMode(.normal)
                context.setLineWidth(1.65)
                context.strokeLineSegments(between: slash)
            }
            if icon == .warning || icon == .liveWarning {
                let badge = CGMutablePath()
                badge.addLines(between: [CGPoint(x: 8, y: 1), CGPoint(x: 12.5, y: 9.5), CGPoint(x: 17, y: 1)])
                badge.closeSubpath()
                context.setBlendMode(.clear)
                context.addPath(badge)
                context.setLineWidth(3)
                context.strokePath()
                context.setBlendMode(.normal)
                context.addPath(badge)
                context.setLineWidth(1)
                context.drawPath(using: .fillStroke)
                context.setBlendMode(.clear)
                context.setLineWidth(1.25)
                context.strokeLineSegments(between: [CGPoint(x: 12.5, y: 6.7), CGPoint(x: 12.5, y: 4.3)])
                context.fillEllipse(in: CGRect(x: 11.8, y: 1.8, width: 1.4, height: 1.4))
            }
            return true
        }
        image.isTemplate = true
        return image
    }
}
