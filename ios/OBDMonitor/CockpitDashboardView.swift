import SwiftUI

private let instrumentGreen = Color(red: 0.48, green: 0.91, blue: 0.40)
private let instrumentDimGreen = Color(red: 0.22, green: 0.38, blue: 0.22)
private let instrumentOrange = Color(red: 1.0, green: 0.43, blue: 0.10)

struct CockpitDashboardView: View {
    @ObservedObject var connection: OBDConnection
    @Binding var styleID: String
    let connect: () -> Void
    let goHome: () -> Void
    @State private var isClean = false

    var body: some View {
        TimelineView(.periodic(from: .now, by: 0.2)) { _ in
            let speed = connection.value(for: .speed).map(Int.init)
            HStack(spacing: 28) {
                Group {
                    if connection.isMonitoring && !connection.shouldDisplay(.speed) {
                        Text("暂无车速数据").foregroundStyle(instrumentDimGreen)
                    } else {
                        CockpitSpeedDial(speed: speed, isDemo: connection.isDemo)
                    }
                }
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                    .contentShape(Rectangle())
                    .onTapGesture(perform: toggleCleanMode)
                if !isClean {
                    sidePanel(speed: speed)
                        .frame(width: 218)
                }
            }
            .padding(.horizontal, isClean ? 0 : 20)
            .padding(.vertical, isClean ? 0 : 12)
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .background(Color.black.ignoresSafeArea())
            .ignoresSafeArea(edges: isClean ? .all : [])
        }
        .statusBarHidden()
        .persistentSystemOverlays(isClean ? .hidden : .automatic)
        .accessibilityAction(named: "切换干净模式", toggleCleanMode)
        .onAppear {
            #if DEBUG
            if ProcessInfo.processInfo.arguments.contains("--clean") { isClean = true }
            #endif
        }
    }

    private func toggleCleanMode() {
        withAnimation(.easeInOut(duration: 0.2)) { isClean.toggle() }
    }

    private func sidePanel(speed: Int?) -> some View {
        VStack(alignment: .leading, spacing: 9) {
            if !isClean {
                HStack {
                    Button(action: goHome) {
                        Image(systemName: "house")
                            .font(.system(size: 20, weight: .medium))
                            .foregroundStyle(instrumentGreen)
                            .frame(width: 56, height: 48)
                            .background(instrumentGreen.opacity(0.06), in: RoundedRectangle(cornerRadius: 10))
                            .contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel("返回主页")
                    .accessibilityIdentifier("cockpit-home-button")
                    Spacer(minLength: 4)
                    InstrumentStylePicker(selection: $styleID, accent: instrumentGreen)
                }
            }
            Spacer(minLength: 0)
            VStack(alignment: .leading, spacing: 18) {
                if connection.shouldDisplay(.speed) {
                    HStack(alignment: .firstTextBaseline, spacing: 8) {
                        Text(speed.map(String.init) ?? "—")
                            .font(.system(size: 67, weight: .light, design: .monospaced))
                            .monospacedDigit()
                            .foregroundStyle(instrumentGreen)
                            .shadow(color: instrumentGreen.opacity(0.2), radius: 4)
                            .contentTransition(.numericText())
                            .minimumScaleFactor(0.7).lineLimit(1)
                        Text("km/h").font(.system(size: 13)).foregroundStyle(instrumentGreen.opacity(0.65))
                    }
                }
                gaugeReading(.rpm)
                HStack(spacing: 18) {
                    gaugeReading(.coolant)
                    gaugeReading(.oil)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            .contentShape(Rectangle())
            .onTapGesture(perform: toggleCleanMode)
            Spacer(minLength: 0)
            if !isClean {
                ConnectionBadge(connection: connection)
                if !connection.isMonitoring {
                    Button(connection.isBusy ? "停止连接" : "连接车辆") {
                        if connection.isBusy { connection.disconnect() } else { connect() }
                    }
                    .font(.system(size: 12, weight: .medium))
                    .buttonStyle(NightPanelButtonStyle())
                }
            }
        }
        .padding(.vertical, 5)
    }

    @ViewBuilder
    private func gaugeReading(_ metric: VehicleMetric) -> some View {
        if connection.shouldDisplay(metric) {
            let value = connection.value(for: metric)
            VStack(alignment: .leading, spacing: 4) {
                Text(metric == .rpm ? "转速" : metric.title)
                    .font(.system(size: 10)).foregroundStyle(instrumentDimGreen)
                HStack(alignment: .firstTextBaseline, spacing: 4) {
                    Text(value.map(metric.format) ?? "—")
                        .font(.system(size: metric == .rpm ? 23 : 21, weight: .regular, design: .monospaced))
                        .monospacedDigit().foregroundStyle(instrumentGreen.opacity(0.85))
                        .contentTransition(.numericText())
                        .animation(metric == .rpm && value != nil ? .linear(duration: 0.16) : nil, value: value)
                    Text(metric.unit).font(.system(size: 9)).foregroundStyle(instrumentDimGreen)
                }
            }
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }
}

private struct NightPanelButtonStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .foregroundStyle(instrumentGreen)
            .padding(.horizontal, 13).padding(.vertical, 9)
            .background(instrumentGreen.opacity(configuration.isPressed ? 0.15 : 0.045),
                        in: RoundedRectangle(cornerRadius: 7))
            .overlay(RoundedRectangle(cornerRadius: 7).stroke(instrumentGreen.opacity(0.3)))
    }
}

private struct CockpitSpeedDial: View {
    let speed: Int?
    let isDemo: Bool

    var body: some View {
        GeometryReader { geometry in
            let diameter = max(0, min(geometry.size.width, geometry.size.height) - 6)
            ZStack {
                Circle().fill(Color(red: 0.012, green: 0.019, blue: 0.012))
                Circle().stroke(Color.white.opacity(0.035), lineWidth: 1)
                ForEach(NightPanelScale.Segment.allCases, id: \.rawValue) { segment in
                    CockpitDialMarkings(segment: segment)
                        .opacity(NightPanelScale.isVisible(segment, speed: speed) ? 1 : 0)
                        .animation(.easeInOut(duration: 0.25), value: NightPanelScale.stage(speed: speed))
                }
                VStack(spacing: 5) {
                    Text("km/h")
                        .font(.system(size: diameter * 0.047, weight: .medium))
                    Text(isDemo ? "模拟" : "OBD")
                        .font(.system(size: diameter * 0.029, weight: .medium))
                        .tracking(3)
                        .opacity(0.45)
                }
                .foregroundStyle(instrumentGreen.opacity(0.65))
                .offset(y: -diameter * 0.13)
                if let speed {
                    CockpitNeedle(speed: Double(speed))
                        .fill(instrumentOrange)
                        .shadow(color: instrumentOrange.opacity(0.45), radius: 3)
                        .animation(.linear(duration: 0.12), value: speed)
                }
                Circle().fill(Color(red: 0.035, green: 0.04, blue: 0.035))
                    .frame(width: diameter * 0.085, height: diameter * 0.085)
                    .overlay(Circle().stroke(instrumentDimGreen.opacity(0.35), lineWidth: 1))
                Circle().fill(instrumentOrange.opacity(speed == nil ? 0.2 : 0.9))
                    .frame(width: diameter * 0.025, height: diameter * 0.025)
                Text("NIGHT PANEL")
                    .font(.system(size: diameter * 0.024, weight: .medium))
                    .tracking(2.5)
                    .foregroundStyle(instrumentDimGreen)
                    .offset(y: diameter * 0.32)
            }
            .frame(width: diameter, height: diameter)
            .position(x: geometry.size.width / 2, y: geometry.size.height / 2)
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("座舱风格车速表")
        .accessibilityValue(speed.map { "每小时 \($0) 公里，已显示 0 至 \(NightPanelScale.visibleMaximum(speed: $0)) 公里刻度" } ?? "暂无有效数据")
    }
}

private struct CockpitDialMarkings: View {
    let segment: NightPanelScale.Segment

    var body: some View {
        Canvas { context, size in
            let center = CGPoint(x: size.width / 2, y: size.height / 2)
            let radius = size.width / 2
            for value in stride(from: 0, through: NightPanelScale.maximum, by: 5) {
                guard NightPanelScale.segment(forMark: value) == segment else { continue }
                let angle = NightPanelScale.angle(speed: Double(value)) * .pi / 180
                let major = value.isMultiple(of: 20)
                let medium = value.isMultiple(of: 10)
                func point(_ r: CGFloat) -> CGPoint {
                    CGPoint(x: center.x + cos(angle) * r, y: center.y + sin(angle) * r)
                }
                var tick = Path()
                tick.move(to: point(radius * 0.94))
                tick.addLine(to: point(radius * (major ? 0.82 : (medium ? 0.86 : 0.89))))
                context.stroke(tick, with: .color(instrumentGreen.opacity(major ? 1 : 0.68)),
                               lineWidth: major ? 2.5 : 1.2)
                if major {
                    let label = Text("\(value)")
                        .font(.system(size: size.width * 0.056, weight: .medium, design: .rounded))
                        .foregroundStyle(instrumentGreen)
                    context.draw(label, at: point(radius * 0.69))
                }
            }
        }
        .shadow(color: instrumentGreen.opacity(0.25), radius: 2)
    }
}

private struct CockpitNeedle: Shape {
    var speed: Double
    var animatableData: Double {
        get { speed }
        set { speed = newValue }
    }

    func path(in rect: CGRect) -> Path {
        let center = CGPoint(x: rect.midX, y: rect.midY)
        let radius = min(rect.width, rect.height) / 2
        let angle = NightPanelScale.angle(speed: speed) * .pi / 180
        func point(_ distance: CGFloat, offset: CGFloat = 0) -> CGPoint {
            CGPoint(x: center.x + cos(angle) * distance - sin(angle) * offset,
                    y: center.y + sin(angle) * distance + cos(angle) * offset)
        }
        var path = Path()
        path.move(to: point(radius * 0.83))
        path.addLine(to: point(radius * 0.08, offset: radius * 0.018))
        path.addLine(to: point(-radius * 0.18, offset: radius * 0.014))
        path.addLine(to: point(-radius * 0.18, offset: -radius * 0.014))
        path.addLine(to: point(radius * 0.08, offset: -radius * 0.018))
        path.closeSubpath()
        return path
    }
}
