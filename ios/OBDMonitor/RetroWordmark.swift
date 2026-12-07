import SwiftUI

/// Neutral speed-stripe emblem: five swept bars of decreasing length.
/// Native vector geometry retains crisp edges at both header and hero sizes.
struct RetroWordmark: Shape {
    func path(in rect: CGRect) -> Path {
        var lettering = Path()
        for index in 0..<5 {
            let width = 300.0 - Double(index) * 45
            lettering.addRoundedRect(in: CGRect(x: Double(index) * 12, y: Double(index) * 12, width: width, height: 8),
                                     cornerSize: CGSize(width: 4, height: 4))
        }
        // Shear the entire outline, including counters, into a fast italic stance.
        let shear = CGAffineTransform(a: 1, b: 0, c: -0.56, d: 1, tx: 32, ty: 0)
        let swept = lettering.applying(shear)
        let bounds = swept.boundingRect
        let scale = min(rect.width / bounds.width, rect.height / bounds.height)
        return swept.applying(CGAffineTransform(translationX: -bounds.minX, y: -bounds.minY))
            .applying(CGAffineTransform(scaleX: scale, y: scale))
            .applying(CGAffineTransform(translationX: rect.midX - bounds.width * scale / 2,
                                       y: rect.midY - bounds.height * scale / 2))
    }
}

struct ParallelogramStripe: Shape {
    func path(in rect: CGRect) -> Path {
        Path { path in
            path.move(to: CGPoint(x: rect.width * 0.12, y: 0))
            path.addLine(to: CGPoint(x: rect.width, y: 0))
            path.addLine(to: CGPoint(x: rect.width * 0.88, y: rect.height))
            path.addLine(to: CGPoint(x: 0, y: rect.height))
            path.closeSubpath()
        }
    }
}
