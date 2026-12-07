import SwiftUI

struct MapStylePicker: View {
    @ObservedObject var model: MapCompanion
    @Environment(\.dismiss) private var dismiss
    @Environment(\.dynamicTypeSize) private var typeSize
    private let accent = Color(red: 1, green: 0.25, blue: 0.66)

    var body: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 20) {
                    Text(model.mapStyleStatus).foregroundStyle(.secondary)
                    LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 16), count: typeSize.isAccessibilitySize ? 1 : 2), spacing: 16) {
                        ForEach(MapVisualStyle.allCases) { style in
                            Button { model.selectMapStyle(style) } label: {
                                VStack(spacing: 14) {
                                    MapStylePreview(style: style).aspectRatio(1, contentMode: .fit)
                                    Text(style.title).font(.headline).foregroundStyle(.primary)
                                    Text(style.detail).font(.footnote).foregroundStyle(.secondary)
                                        .multilineTextAlignment(.center).frame(minHeight: 38)
                                    Image(systemName: model.mapStyle == style ? "checkmark.circle.fill" : "circle")
                                        .foregroundStyle(model.mapStyle == style ? accent : .secondary)
                                }
                                .padding(14).frame(maxWidth: .infinity)
                                .background(Color.white.opacity(0.045), in: RoundedRectangle(cornerRadius: 22))
                                .overlay(RoundedRectangle(cornerRadius: 22).stroke(model.mapStyle == style ? accent : .gray.opacity(0.2), lineWidth: model.mapStyle == style ? 3 : 1))
                            }
                            .buttonStyle(.plain)
                            .accessibilityLabel(style.title)
                            .accessibilityValue(model.mapStyle == style ? "已选择，\(model.mapStyleStatus)" : "未选择")
                            .accessibilityIdentifier("map-style-\(style.rawValue)")
                        }
                    }
                    Text("点选即切换；未连接时会保存选择。预览为示意地图。")
                        .font(.footnote).foregroundStyle(.secondary)
                }.padding(20)
            }
            .navigationTitle("地图模式")
            .toolbar { Button("完成") { dismiss() } }
        }
        .preferredColorScheme(.dark)
    }
}

/// Local schematic previews never download map data or request location.
private struct MapStylePreview: View {
    let style: MapVisualStyle
    var body: some View {
        Canvas { context, size in
            let side = min(size.width, size.height)
            context.scaleBy(x: side / 200, y: side / 200)
            let bounds = CGRect(x: 0, y: 0, width: 200, height: 200)
            context.clip(to: Path(ellipseIn: bounds))
            func color(_ hex: UInt32) -> Color {
                Color(red: Double(hex >> 16 & 255) / 255, green: Double(hex >> 8 & 255) / 255, blue: Double(hex & 255) / 255)
            }
            func line(_ points: [CGPoint], _ hex: UInt32, _ width: CGFloat) {
                var path = Path(); path.addLines(points)
                context.stroke(path, with: .color(color(hex)), style: StrokeStyle(lineWidth: width, lineCap: .round, lineJoin: .round))
            }
            func swatch(_ role: UInt32) -> UInt32 {
                let value = UInt32(mini_phone_style_color(UInt32(style.rawValue), role))
                return ((value >> 11) * 255 / 31) << 16 | (((value >> 5) & 63) * 255 / 63) << 8 | ((value & 31) * 255 / 31)
            }
            if style != .greenRadar {
                context.fill(Path(bounds), with: .color(color(swatch(0))))
                context.fill(Path(CGRect(x: 0, y: 0, width: 38, height: 200)), with: .color(color(swatch(4))))
                context.fill(Path(CGRect(x: 40, y: 0, width: 28, height: 130)), with: .color(color(swatch(5))))
                for x in stride(from: 82, through: 180, by: 34) {
                    for y in stride(from: 20, through: 180, by: 38) {
                        context.fill(Path(CGRect(x: x, y: y, width: 21, height: 22)), with: .color(color(swatch(6))))
                    }
                }
                for y in stride(from: 12, through: 202, by: 38) {
                    line([CGPoint(x: 35, y: y), CGPoint(x: 210, y: y)], swatch(1), 9)
                    line([CGPoint(x: 35, y: y), CGPoint(x: 210, y: y)], swatch(3), 4)
                }
                for x in [72, 110, 148, 186] {
                    line([CGPoint(x: x, y: -10), CGPoint(x: x-7, y: 210)], swatch(1), 11)
                    line([CGPoint(x: x, y: -10), CGPoint(x: x-7, y: 210)], swatch(2), 5)
                }
                line([CGPoint(x: 106, y: 140), CGPoint(x: 108, y: 88), CGPoint(x: 150, y: 88), CGPoint(x: 152, y: 32)], swatch(9), 10)
                line([CGPoint(x: 106, y: 140), CGPoint(x: 108, y: 88), CGPoint(x: 150, y: 88), CGPoint(x: 152, y: 32)], swatch(8), 5)
            } else {
                context.fill(Path(bounds), with: .color(color(0x32cf4c)))
                for n in stride(from: 0, through: 200, by: 25) {
                    line([CGPoint(x: n, y: 0), CGPoint(x: n, y: 200)], 0x28a241, 0.7)
                    line([CGPoint(x: 0, y: n), CGPoint(x: 200, y: n)], 0x28a241, 0.7)
                }
                for r: CGFloat in [35, 65, 92] {
                    context.stroke(Path(ellipseIn: CGRect(x: 100-r, y: 100-r, width: 2*r, height: 2*r)), with: .color(color(0x187836)), lineWidth: 1.5)
                }
                var sweep = Path(); sweep.move(to: CGPoint(x: 100, y: 100))
                sweep.addArc(center: CGPoint(x: 100, y: 100), radius: 100, startAngle: .degrees(-65), endAngle: .degrees(-30), clockwise: false)
                sweep.closeSubpath(); context.fill(sweep, with: .color(.white.opacity(0.22)))
                line([CGPoint(x: 100, y: 127), CGPoint(x: 100, y: 88), CGPoint(x: 132, y: 88)], 0xf6f18d, 4)
                context.fill(Path(ellipseIn: CGRect(x: 140, y: 48, width: 11, height: 11)), with: .color(color(0xffce3d)))
            }
            var arrow = Path(); arrow.addLines([CGPoint(x: 100, y: 113), CGPoint(x: 91, y: 136), CGPoint(x: 100, y: 131), CGPoint(x: 109, y: 136)])
            arrow.closeSubpath(); context.fill(arrow, with: .color(.white)); context.stroke(arrow, with: .color(.black), lineWidth: 1.5)
            context.stroke(Path(ellipseIn: bounds.insetBy(dx: 2, dy: 2)), with: .color(.black.opacity(0.7)), lineWidth: 4)
        }
        .accessibilityHidden(true)
    }
}
