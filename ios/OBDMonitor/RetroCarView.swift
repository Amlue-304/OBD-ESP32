import SwiftUI
import UIKit

struct RetroCarView: View {
    let input: RetroCarInput
    @State private var motion = RetroCarMotion()
    @State private var lastFrame: Double?
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.scenePhase) private var scenePhase
    private let artwork = CGRect(x: 0, y: 0, width: 1981, height: 793)
    private let wheels = [CGPoint(x: 402, y: 545), CGPoint(x: 1585, y: 549)]

    private var animationLayer: AnyView {
        AnyView(TimelineView(.animation(minimumInterval: 1.0 / 120,
                                paused: reduceMotion || scenePhase != .active || (motion.speed == 0 && (input.speed ?? 0) == 0))) { timeline in
            Canvas { context, size in
                let scale = min(size.width / artwork.width, size.height / artwork.height)
                context.translateBy(x: (size.width - artwork.width * scale) / 2,
                                    y: (size.height - artwork.height * scale) / 2)
                context.scaleBy(x: scale, y: scale)
                let textures = RetroCarTextures.shared
                drawAirflow(context: &context)
                for index in wheels.indices { drawWheel(index, textures: textures, context: &context) }
                var body = context
                body.translateBy(x: 995, y: 550 + motion.heave)
                body.rotate(by: .degrees(motion.pitch))
                body.translateBy(x: -995, y: -550)
                body.draw(Image(uiImage: textures.body), in: artwork)

            }
            .onChange(of: timeline.date) { _, _ in step() }
        }
        .clipped())
    }

    var body: some View {
        AnyView(animationLayer
        .onChange(of: input, initial: true) { _, _ in synchronize() }
        .onChange(of: reduceMotion) { _, _ in lastFrame = nil; synchronize() }
        .onChange(of: scenePhase) { _, phase in
            lastFrame = nil
            if phase != .active { motion.advance(dt: 0, now: ProcessInfo.processInfo.systemUptime, reducedMotion: true) }
            else { synchronize() }
        }
        .accessibilityLabel("白色复古跑车，车轮与悬挂动态示意")
        .accessibilityIdentifier("retro-car-art"))
    }

    private func synchronize() {
        let now = ProcessInfo.processInfo.systemUptime
        motion.receive(input, now: now)
        motion.advance(dt: 0, now: now, reducedMotion: reduceMotion)
        if lastFrame == nil { lastFrame = now }
    }
    private func step() {
        let now = ProcessInfo.processInfo.systemUptime
        motion.receive(input, now: now)
        motion.advance(dt: now - (lastFrame ?? now), now: now, reducedMotion: reduceMotion)
        lastFrame = now
    }

    private func drawWheel(_ index: Int, textures: RetroCarTextures, context: inout GraphicsContext) {
        let center = wheels[index]
        let tyreRect = CGRect(x: center.x - 157, y: center.y - 161, width: 314, height: 322)
        context.draw(Image(uiImage: textures.tyres[index]), in: tyreRect)
        let rimRect = CGRect(x: center.x - 115, y: center.y - 117, width: 230, height: 234)
        let blur = RetroCarMotion.wheelBlur(speed: motion.speed)
        var rim = context
        rim.clip(to: Path(ellipseIn: rimRect))
        // A cached 40-angle exposure gives a stable circular blur at road speed.
        // Do not rotate a crisp five-spoke bitmap rapidly: it appears to run backwards.
        rim.draw(Image(uiImage: textures.blurredRims[index]), in: rimRect)
        if blur < 1 {
            rim.opacity = 1 - blur
            rim.translateBy(x: center.x, y: center.y)
            rim.scaleBy(x: 1, y: 117.0 / 115)
            rim.rotate(by: .radians(-motion.wheelAngle))
            rim.scaleBy(x: 1, y: 115.0 / 117)
            rim.translateBy(x: -center.x, y: -center.y)
            rim.draw(Image(uiImage: textures.rims[index]), in: rimRect)
        }
    }

    private func drawAirflow(context: inout GraphicsContext) {
        guard motion.windOpacity > 0 else { return }
        for lane in 0..<4 {
            let offset = Double(lane) * 23
            var path = Path()
            path.move(to: CGPoint(x: -180, y: 330 - offset))
            path.addCurve(to: CGPoint(x: 620, y: 242 - offset),
                          control1: CGPoint(x: 180, y: 302 - offset), control2: CGPoint(x: 420, y: 268 - offset))
            path.addCurve(to: CGPoint(x: 1090, y: 62 - offset * 0.6),
                          control1: CGPoint(x: 830, y: 211 - offset), control2: CGPoint(x: 906, y: 42 - offset * 0.6))
            path.addCurve(to: CGPoint(x: 2200, y: 200 - offset),
                          control1: CGPoint(x: 1400, y: 90 - offset), control2: CGPoint(x: 1860, y: 184 - offset))
            context.stroke(path, with: .color(Color(red: 0.70, green: 0.80, blue: 0.88).opacity(motion.windOpacity)),
                           style: StrokeStyle(lineWidth: lane == 1 ? 3 : 2, lineCap: .round,
                                              dash: [175, 725], dashPhase: -motion.windPhase + Double(lane) * 180))
        }
    }
}

/// Fixed, in-memory render textures. Prepared once, never per frame or on disk.
/// The bundled PNG remains untouched; only 2 small rim exposures are generated.
private struct RetroCarTextures {
    static let shared = RetroCarTextures()
    let body: UIImage
    let tyres: [UIImage]
    let rims: [UIImage]
    let blurredRims: [UIImage]

    private init() {
        let source = UIImage(named: "RetroCar") ?? UIImage()
        let bounds = CGRect(x: 0, y: 0, width: 1981, height: 793)
        let centers = [CGPoint(x: 402, y: 545), CGPoint(x: 1585, y: 549)]
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = false
        body = UIGraphicsImageRenderer(size: bounds.size, format: format).image { renderer in
            source.draw(in: bounds)
            renderer.cgContext.setBlendMode(.clear)
            for center in centers {
                renderer.cgContext.fillEllipse(in: CGRect(x: center.x - 157, y: center.y - 161, width: 314, height: 322))
            }
        }
        func crop(center: CGPoint, radii: CGSize) -> UIImage {
            let size = CGSize(width: radii.width * 2, height: radii.height * 2)
            return UIGraphicsImageRenderer(size: size, format: format).image { renderer in
                renderer.cgContext.addEllipse(in: CGRect(origin: .zero, size: size))
                renderer.cgContext.clip()
                source.draw(in: CGRect(x: radii.width - center.x, y: radii.height - center.y,
                                       width: bounds.width, height: bounds.height))
            }
        }
        tyres = centers.map { crop(center: $0, radii: CGSize(width: 157, height: 161)) }
        let faces = centers.map { crop(center: $0, radii: CGSize(width: 115, height: 117)) }
        rims = faces
        blurredRims = faces.map { face in
            UIGraphicsImageRenderer(size: face.size, format: format).image { renderer in
                let cg = renderer.cgContext
                cg.addEllipse(in: CGRect(origin: .zero, size: face.size)); cg.clip()
                for exposure in 0..<40 {
                    cg.saveGState()
                    cg.translateBy(x: face.size.width / 2, y: face.size.height / 2)
                    cg.scaleBy(x: 1, y: 117.0 / 115)
                    cg.rotate(by: Double(exposure) / 40 * 2 * .pi)
                    cg.scaleBy(x: 1, y: 115.0 / 117)
                    // Running average; opaque interior avoids darkening with each exposure.
                    face.draw(in: CGRect(x: -face.size.width / 2, y: -face.size.height / 2,
                                         width: face.size.width, height: face.size.height),
                              blendMode: .normal, alpha: 1 / Double(exposure + 1))
                    cg.restoreGState()
                }
            }
        }
    }
}
