import SwiftUI

/// Hand-drawn numeral paths with tapered brush edges, dry bristles and ink flecks.
/// Deterministic marks: never regenerate random speckles on an animation frame.
struct RetroInkGear: View, Equatable {
    let gear: String

    var body: some View {
        Canvas { context, size in
            let scale = min(size.width / 125, size.height / 155)
            context.translateBy(x: (size.width - 125 * scale) / 2, y: (size.height - 155 * scale) / 2)
            context.scaleBy(x: scale, y: scale)
            let paths = strokes
            var ink = Path()
            for (index, points) in paths.enumerated() {
                ink.addPath(brush(points, seed: Double(index) * 1.7))
            }
            context.drawLayer { layer in
                layer.fill(ink, with: .color(Color(white: 0.68)))
                // Long dry-brush cuts follow the swept direction instead of a regular font mask.
                var dry = layer
                dry.clip(to: ink)
                dry.blendMode = .destinationOut
                for index in 0..<24 {
                    let x = 12 + Double((index * 37) % 92)
                    let y = 7 + Double((index * 29) % 127)
                    var scratch = Path()
                    scratch.move(to: CGPoint(x: x, y: y))
                    scratch.addLine(to: CGPoint(x: x - 4, y: y + 12 + Double(index % 4) * 5))
                    dry.stroke(scratch, with: .color(.black.opacity(index.isMultiple(of: 3) ? 0.80 : 0.45)),
                               style: StrokeStyle(lineWidth: index.isMultiple(of: 4) ? 1.5 : 0.7, lineCap: .round))
                }
                // Sparse, asymmetric splashes extend actual brush endpoints, not a cloud of dots.
                for (index, point) in paths.flatMap({ [$0.first!, $0.last!] }).enumerated() {
                    for drop in 0..<3 {
                        let d = Double(drop)
                        let x = point.x + (index.isMultiple(of: 2) ? -1 : 1) * (10 + d * 5)
                        let y = point.y + (index.isMultiple(of: 2) ? -1 : 1) * (5 + d * 3)
                        layer.fill(Path(ellipseIn: CGRect(x: x, y: y, width: 3.6 - d, height: 5.5 - d)),
                                   with: .color(Color(white: 0.68).opacity(0.8 - d * 0.18)))
                    }
                }
            }
        }
        .opacity(0.5)
        .accessibilityLabel("模拟档位 \(gear)")
    }

    private var strokes: [[CGPoint]] {
        let coordinates: [[(Double, Double)]]
        switch gear {
        case "1": coordinates = [[(25,40),(65,16),(61,69),(51,130)]]
        case "2": coordinates = [[(25,37),(42,17),(75,19),(88,40),(72,64),(41,88),(21,125),(81,123)]]
        case "3": coordinates = [[(21,25),(56,17),(84,26),(71,54),(48,66),(76,73),(82,99),(59,126),(22,120)]]
        case "4": coordinates = [[(67,15),(24,87),(88,83)],[(76,38),(63,131)]]
        case "5": coordinates = [[(89,20),(39,20),(27,69),(59,60),(81,78),(72,112),(43,130),(19,115)]]
        case "6": coordinates = [[(85,18),(56,21),(29,57),(20,102),(39,127),(69,118),(80,88),(64,70),(28,82)]]
        case "N": coordinates = [[(22,133),(33,20),(78,126),(89,18)]]
        default: coordinates = []
        }
        return coordinates.map { $0.map { CGPoint(x: $0.0 + (140 - $0.1) * 0.12 + 8, y: $0.1 + 6) } }
    }

    private func brush(_ controls: [CGPoint], seed: Double) -> Path {
        guard controls.count >= 2 else { return Path() }
        // Catmull-Rom sampling forms a flowing brush centreline with variable pressure.
        var samples: [CGPoint] = []
        for segment in 0..<(controls.count - 1) {
            let a = controls[max(0, segment - 1)], b = controls[segment]
            let c = controls[segment + 1], d = controls[min(controls.count - 1, segment + 2)]
            for step in 0..<12 {
                let t = Double(step) / 12, t2 = t * t, t3 = t2 * t
                func curve(_ a: Double, _ b: Double, _ c: Double, _ d: Double) -> Double {
                    0.5 * (2*b + (-a+c)*t + (2*a-5*b+4*c-d)*t2 + (-a+3*b-3*c+d)*t3)
                }
                samples.append(CGPoint(x: curve(a.x,b.x,c.x,d.x), y: curve(a.y,b.y,c.y,d.y)))
            }
        }
        samples.append(controls.last!)
        var left: [CGPoint] = [], right: [CGPoint] = []
        for index in samples.indices {
            let previous = samples[max(0, index - 1)], next = samples[min(samples.count - 1, index + 1)]
            let dx = next.x - previous.x, dy = next.y - previous.y
            let length = max(0.001, hypot(dx, dy))
            let pressure = 10.5 + sin(Double(index) * 0.21 + seed) * 2.5 + sin(Double(index) * 1.9) * 0.7
            let taper = min(1, 0.35 + Double(min(index, samples.count - 1 - index)) / 5)
            let w = pressure * taper
            left.append(CGPoint(x: samples[index].x - dy / length * w, y: samples[index].y + dx / length * w))
            right.append(CGPoint(x: samples[index].x + dy / length * w, y: samples[index].y - dx / length * w))
        }
        return Path { path in
            path.move(to: left[0])
            for point in left.dropFirst() { path.addLine(to: point) }
            for point in right.reversed() { path.addLine(to: point) }
            path.closeSubpath()
        }
    }
}
