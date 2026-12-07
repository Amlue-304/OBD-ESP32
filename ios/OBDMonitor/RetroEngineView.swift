import SwiftUI

/// The static art is the material source. Moving parts are clipped/drawn in
/// artwork coordinates at runtime; no frame images or sample history are saved.
struct RetroEngineView: View {
    let input: RetroEngineInput
    @State private var motion = RetroEngineMotion()
    @State private var lastFrame: Double?
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.scenePhase) private var scenePhase

    private var moving: Bool {
        (input.rpm ?? 0) > 1 || motion.rpm > 1 || motion.impulseStrength > 0.002 ||
        abs((motion.throttle ?? 0) - (input.throttle ?? 0) / 100) > 0.001
    }

    private var animationLayer: AnyView {
        AnyView(TimelineView(.animation(minimumInterval: 1.0 / 60,
                                paused: reduceMotion || scenePhase != .active || !moving)) { timeline in
            Canvas { context, size in
                let scale = min(size.width / 1312, size.height / 1199)
                context.translateBy(x: (size.width - 1312 * scale) / 2, y: (size.height - 1199 * scale) / 2)
                context.scaleBy(x: scale, y: scale)
                let image = context.resolve(Image("RetroEngine"))
                let rect = CGRect(x: 0, y: 0, width: 1312, height: 1199)
                context.draw(image, in: rect)
                drawBelt(context: &context)
                let pulleys: [(CGPoint, CGSize, Double)] = [
                    (CGPoint(x: 282, y: 925), CGSize(width: 103, height: 127), -0.14),
                    (CGPoint(x: 124, y: 691), CGSize(width: 60, height: 84), -0.14),
                    (CGPoint(x: 493, y: 817), CGSize(width: 49, height: 63), -0.18),
                    (CGPoint(x: 491, y: 981), CGSize(width: 55, height: 68), -0.18)
                ]
                for (index, pulley) in pulleys.enumerated() {
                    drawPulley(image: image, center: pulley.0, radii: pulley.1, tilt: pulley.2,
                               angle: motion.pulleyAngles[index], context: &context)
                }
                drawHoses(context: &context)
                drawThrottle(opening: motion.throttle ?? 0, context: &context)
            }
            .rotationEffect(.degrees(motion.rotation), anchor: UnitPoint(x: 0.50, y: 0.88))
            .offset(x: motion.offsetX, y: motion.offsetY)
            .onChange(of: timeline.date) { _, _ in step() }
        })
    }

    var body: some View {
        AnyView(animationLayer
        .onChange(of: input, initial: true) { _, _ in synchronize() }
        .onChange(of: reduceMotion) { _, _ in lastFrame = nil; synchronize() }
        .onChange(of: scenePhase) { _, phase in
            lastFrame = nil
            if phase != .active {
                motion.advance(dt: 0, now: ProcessInfo.processInfo.systemUptime, reducedMotion: true)
            } else { synchronize() }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("F20C 发动机动态示意")
        .accessibilityValue(input.rpm.map { "\(Int($0)) rpm" } ?? "暂无转速数据")
        .accessibilityIdentifier("retro-engine-art"))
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

    private func drawPulley(image: GraphicsContext.ResolvedImage, center: CGPoint, radii: CGSize,
                            tilt: Double, angle: Double, context: inout GraphicsContext) {
        // Undo ellipse projection, rotate the original face, then project back.
        // The outer rim/housing stays on the base layer.
        var projected = Path(ellipseIn: CGRect(x: -1, y: -1, width: 2, height: 2))
        let transform = CGAffineTransform(translationX: center.x, y: center.y)
            .rotated(by: tilt).scaledBy(x: radii.width, y: radii.height)
        projected = projected.applying(transform)
        var face = context
        face.clip(to: projected)
        face.translateBy(x: center.x, y: center.y)
        face.rotate(by: .radians(tilt))
        face.scaleBy(x: radii.width, y: radii.height)
        face.rotate(by: .radians(angle))
        face.scaleBy(x: 1 / radii.width, y: 1 / radii.height)
        face.rotate(by: .radians(-tilt))
        face.translateBy(x: -center.x, y: -center.y)
        face.draw(image, in: CGRect(x: 0, y: 0, width: 1312, height: 1199))
    }

    private func drawBelt(context: inout GraphicsContext) {
        // Small ribs on the existing exposed runs, rather than a luminous schematic belt.
        var runs = Path()
        runs.move(to: CGPoint(x: 175, y: 640)); runs.addLine(to: CGPoint(x: 471, y: 752))
        runs.move(to: CGPoint(x: 70, y: 754)); runs.addLine(to: CGPoint(x: 185, y: 951))
        runs.move(to: CGPoint(x: 563, y: 839)); runs.addLine(to: CGPoint(x: 566, y: 954))
        context.stroke(runs, with: .color(Color(white: 0.055)), lineWidth: 8)
        context.stroke(runs, with: .color(Color(white: 0.33).opacity(0.75)),
                       style: StrokeStyle(lineWidth: 5, lineCap: .butt, dash: [2, 16], dashPhase: -motion.beltPhase))
    }

    private func drawHoses(context: inout GraphicsContext) {
        let flex = motion.hoseFlex
        var hoses = Path()
        hoses.move(to: CGPoint(x: 1044, y: 174))
        hoses.addCurve(to: CGPoint(x: 1111, y: 268),
                       control1: CGPoint(x: 1098 + flex, y: 182), control2: CGPoint(x: 1125 + flex, y: 205))
        hoses.move(to: CGPoint(x: 756, y: 611))
        hoses.addCurve(to: CGPoint(x: 796, y: 753),
                       control1: CGPoint(x: 790 + flex, y: 627), control2: CGPoint(x: 769 + flex, y: 717))
        context.stroke(hoses, with: .color(Color(white: 0.035)), style: StrokeStyle(lineWidth: 21, lineCap: .round))
        context.stroke(hoses, with: .linearGradient(Gradient(colors: [Color(white: 0.20), Color(white: 0.055)]),
                                                   startPoint: CGPoint(x: 730, y: 150), endPoint: CGPoint(x: 1130, y: 760)),
                       style: StrokeStyle(lineWidth: 13, lineCap: .round))
    }

    private func drawThrottle(opening: Double, context: inout GraphicsContext) {
        // One opaque housing covers the original raster bore. Never resample the old
        // shaft/plate into the moving layer: that produced the previous doubled rings.
        var valve = context
        // Match the raster engine's oblique bore: top leans left, shaft falls to
        // the right. Both projected axes share one transform, including the plate.
        valve.concatenate(CGAffineTransform(a: 1.152, b: 0.3072, c: 0.2816, d: 1.4336, tx: 894, ty: 663))
        let outer = Path(ellipseIn: CGRect(x: -68, y: -68, width: 136, height: 136))
        valve.fill(outer, with: .linearGradient(Gradient(colors: [Color(white: 0.85), Color(white: 0.38), Color(white: 0.66)]),
                                              startPoint: CGPoint(x: -55, y: -55), endPoint: CGPoint(x: 55, y: 55)))
        valve.stroke(outer, with: .color(Color(white: 0.19)), lineWidth: 2)
        let bore = Path(ellipseIn: CGRect(x: -54, y: -54, width: 108, height: 108))
        valve.fill(bore, with: .color(Color(white: 0.035)))
        // One continuous copper butterfly and one fixed shaft, for every connection state.
        let height = 102 * max(0.04, cos(min(max(opening, 0), 1) * .pi / 2))
        let plate = Path(ellipseIn: CGRect(x: -51, y: -height / 2, width: 102, height: height))
        valve.fill(plate, with: .linearGradient(Gradient(colors: [
            Color(red: 0.78, green: 0.69, blue: 0.44), Color(red: 0.48, green: 0.39, blue: 0.20)]),
            startPoint: CGPoint(x: -35, y: -40), endPoint: CGPoint(x: 35, y: 40)))
        var shaft = Path(); shaft.move(to: CGPoint(x: -54, y: 0)); shaft.addLine(to: CGPoint(x: 54, y: 0))
        valve.stroke(shaft, with: .color(Color(white: 0.28)), lineWidth: 7)
        valve.stroke(shaft, with: .color(Color(white: 0.72)), lineWidth: 3)
        for x in [-21.0, 21] {
            valve.fill(Path(ellipseIn: CGRect(x: x - 2, y: -2, width: 4, height: 4)), with: .color(Color(white: 0.20)))
        }
    }
}
