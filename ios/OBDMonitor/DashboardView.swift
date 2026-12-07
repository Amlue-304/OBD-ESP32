import SwiftUI

let dashboardAccent = Color(red: 0.98, green: 0.78, blue: 0.25)
private let dashboardBackground = Color(red: 0.055, green: 0.065, blue: 0.075)

struct DashboardView: View {
    @ObservedObject var connection: OBDConnection
    let openConnection: () -> Void
    let goHome: () -> Void
    @AppStorage(InstrumentStyle.preferenceKey) private var styleID = InstrumentStyle.cockpitNight.rawValue

    private var style: InstrumentStyle { InstrumentStyle(rawValue: styleID) ?? .cockpitNight }

    var body: some View {
        Group {
            if style == .retro {
                RetroDashboardView(connection: connection, styleID: $styleID, connect: openConnection, goHome: goHome)
            } else if style == .sportTrack {
                SportTrackDashboardView(connection: connection, styleID: $styleID, connect: openConnection, goHome: goHome)
            } else if style == .sportPerformance {
                SportDashboardView(connection: connection, styleID: $styleID, connect: openConnection, goHome: goHome)
            } else if style == .cockpitNight {
                CockpitDashboardView(connection: connection, styleID: $styleID, connect: openConnection, goHome: goHome)
            } else {
                classicDashboard
            }
        }
        .onAppear { updateStyle() }
        .onChange(of: styleID) { _, _ in updateStyle() }
    }

    private func updateStyle() {
        InstrumentOrientation.apply(style)
        connection.setPollingFocus(style == .retro ? .retro : .speedometer)
    }

    private var classicDashboard: some View {
        GeometryReader { geometry in
            let landscape = geometry.size.width > geometry.size.height
            TimelineView(.periodic(from: .now, by: 0.25)) { _ in
                let value = connection.value(for: .speed).map(Int.init)
                VStack(spacing: landscape ? 12 : 22) {
                    header
                    if landscape {
                        HStack(spacing: 32) {
                            speedInstrument(value: value)
                            controls
                                .frame(maxWidth: 310)
                        }
                    } else {
                        Spacer(minLength: 0)
                        speedInstrument(value: value)
                            .frame(maxHeight: 390)
                        Spacer(minLength: 0)
                        controls
                    }
                }
                .padding(.horizontal, landscape ? 28 : 24)
                .padding(.vertical, 18)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            }
        }
        .background(dashboardBackground.ignoresSafeArea())
    }

    @ViewBuilder
    private func speedInstrument(value: Int?) -> some View {
        if connection.isMonitoring && !connection.shouldDisplay(.speed) {
            ContentUnavailableView("暂无车速数据", systemImage: "speedometer")
        } else {
            SpeedDial(speed: value, demo: connection.isDemo)
        }
    }

    private var header: some View {
        HStack(spacing: 10) {
            Button(action: goHome) { Image(systemName: "house").frame(width: 28, height: 32) }
                .tint(dashboardAccent).accessibilityLabel("返回主页")
            VStack(alignment: .leading, spacing: 3) {
                Text("OBD MONITOR")
                    .font(.system(size: 16, weight: .bold, design: .rounded))
                    .tracking(2)
                    .lineLimit(1)
                    .minimumScaleFactor(0.7)
                Text("车速仪表")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            Spacer()
            InstrumentStylePicker(selection: $styleID, accent: dashboardAccent)
            ConnectionBadge(connection: connection)
        }
    }

    private var controls: some View {
        Group {
            if connection.isMonitoring {
                ViewThatFits {
                    HStack(spacing: 9) {
                        ForEach([VehicleMetric.rpm, .coolant, .oil].filter { connection.shouldDisplay($0) }) { metric in
                            MetricCard(connection: connection, metric: metric, compact: true)
                        }
                    }
                    VStack(spacing: 9) {
                        ForEach([VehicleMetric.rpm, .coolant, .oil].filter { connection.shouldDisplay($0) }) { metric in
                            MetricCard(connection: connection, metric: metric, compact: true)
                        }
                    }
                }
            } else {
                VStack(spacing: 12) {
                    Text(connection.detail).font(.footnote).foregroundStyle(.secondary)
                    Button(connection.isBusy ? "停止连接" : "连接车辆") {
                        if connection.isBusy { connection.disconnect() }
                        else { openConnection() }
                    }
                    .buttonStyle(.borderedProminent).tint(dashboardAccent).foregroundStyle(.black)
                }.frame(maxWidth: 310)
            }
        }
    }
}

struct InstrumentStylePicker: View {
    @Binding var selection: String
    let accent: Color

    var body: some View {
        Menu {
            Picker("仪表风格", selection: $selection) {
                ForEach(InstrumentStyle.allCases) { style in
                    Label(style.title, systemImage: style.symbol)
                        .tag(style.rawValue)
                }
            }
        } label: {
            Label("风格", systemImage: "square.grid.2x2")
                .font(.system(size: 13, weight: .medium))
                .foregroundStyle(accent)
                .padding(.horizontal, 11).padding(.vertical, 8)
                .overlay(Capsule().stroke(accent.opacity(0.25), lineWidth: 1))
        }
        .accessibilityIdentifier("instrument-style-picker")
    }
}

private struct SpeedDial: View {
    let speed: Int?
    let demo: Bool

    var body: some View {
        GeometryReader { geometry in
            let side = min(geometry.size.width, geometry.size.height)
            let diameter = max(0, side - 30)
            ZStack {
                Circle().trim(from: 0, to: 2.0 / 3)
                    .stroke(Color.white.opacity(0.08), style: StrokeStyle(lineWidth: 7, lineCap: .round))
                    .rotationEffect(.degrees(150))
                if let speed {
                    Circle().trim(from: 0, to: min(Double(speed) / 260, 1) * 2 / 3)
                        .stroke(dashboardAccent, style: StrokeStyle(lineWidth: 7, lineCap: .round))
                        .rotationEffect(.degrees(150))
                        .animation(.linear(duration: 0.1), value: speed)
                }
                Canvas { context, size in
                    let center = CGPoint(x: size.width / 2, y: size.height / 2)
                    let radius = size.width / 2
                    for index in 0...26 {
                        let angle = (150 + Double(index) / 26 * 240) * .pi / 180
                        let major = index.isMultiple(of: 4) || index == 26
                        func point(_ r: CGFloat) -> CGPoint {
                            CGPoint(x: center.x + cos(angle) * r, y: center.y + sin(angle) * r)
                        }
                        var tick = Path()
                        tick.move(to: point(radius - 13))
                        tick.addLine(to: point(radius - (major ? 25 : 19)))
                        context.stroke(tick, with: .color(.white.opacity(major ? 0.55 : 0.18)), lineWidth: major ? 2 : 1)
                        if major {
                            let label = Text("\(index * 10)")
                                .font(.system(size: 11, weight: .medium, design: .rounded))
                                .foregroundStyle(Color.white.opacity(0.5))
                            context.draw(label, at: point(radius - 42))
                        }
                    }
                }
                VStack(spacing: 3) {
                    Text(speed.map(String.init) ?? "—")
                        .font(.system(size: diameter * 0.28, weight: .medium, design: .rounded))
                        .monospacedDigit()
                        .contentTransition(.numericText())
                        .foregroundStyle(.white)
                        .minimumScaleFactor(0.6)
                        .lineLimit(1)
                    Text("km/h")
                        .font(.system(size: 16, weight: .medium))
                        .foregroundStyle(.secondary)
                }
                .offset(y: diameter * 0.04)
            }
            .frame(width: diameter, height: diameter)
            .position(x: geometry.size.width / 2, y: geometry.size.height / 2)
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(demo ? "模拟车速" : "车辆车速")
        .accessibilityValue(speed.map { "每小时 \($0) 公里" } ?? "暂无有效数据")
    }
}
