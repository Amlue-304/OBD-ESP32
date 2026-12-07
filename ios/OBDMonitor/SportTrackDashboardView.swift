import SwiftUI

private let trackWhite = Color(red: 0.90, green: 0.93, blue: 0.96)
private let trackAmber = Color(red: 1, green: 0.80, blue: 0.33)
private let trackRed = Color(red: 0.95, green: 0.30, blue: 0.34)

/// A separate car-free layout, sharing the same read-only telemetry session.
struct SportTrackDashboardView: View {
    @ObservedObject var connection: OBDConnection
    @Binding var styleID: String
    let connect: () -> Void
    let goHome: () -> Void

    var body: some View {
        GeometryReader { geometry in
            let height = geometry.size.height
            TimelineView(.periodic(from: .now, by: 0.2)) { _ in
                let rpm = connection.shouldDisplay(.rpm) ? connection.value(for: .rpm) : nil
                let speed = connection.shouldDisplay(.speed) ? connection.value(for: .speed) : nil
                VStack(spacing: 8) {
                    header
                    TrackRPMRibbon(rpm: rpm).frame(height: height * 0.32)
                    HStack(spacing: 24) {
                        VStack(spacing: 0) {
                            Text("GEAR").font(.system(size: 12, weight: .medium)).tracking(3)
                                .foregroundStyle(trackWhite.opacity(0.6))
                            Text(connection.demoGearText ?? "—")
                                .font(.system(size: height * 0.36, weight: .medium, design: .rounded))
                                .monospacedDigit().lineLimit(1).minimumScaleFactor(0.6)
                                .foregroundStyle(trackWhite)
                            if !connection.isDemo {
                                Text("档位暂无数据").font(.system(size: 10)).foregroundStyle(trackWhite.opacity(0.45))
                            }
                        }
                        .frame(maxWidth: .infinity)
                        .accessibilityElement(children: .ignore)
                        .accessibilityLabel("档位")
                        .accessibilityValue(connection.demoGearDescription)
                        .accessibilityIdentifier("track-gear")
                        VStack(alignment: .leading, spacing: 16) {
                            HStack(alignment: .firstTextBaseline, spacing: 10) {
                                Text(rpm.map { Int($0.rounded()).formatted() } ?? "—")
                                    .font(.system(size: height * 0.19, weight: .light))
                                    .tracking(-2).monospacedDigit()
                                    .contentTransition(.numericText())
                                    .animation(rpm == nil ? nil : .linear(duration: 0.16), value: rpm)
                                    .foregroundStyle((rpm ?? 0) >= 6500 ? trackRed : (rpm ?? 0) >= 5500 ? trackAmber : trackWhite)
                                    .accessibilityIdentifier("track-rpm")
                                Text("RPM").font(.system(size: 12)).foregroundStyle(trackWhite.opacity(0.6))
                            }
                            .lineLimit(1).minimumScaleFactor(0.65)
                            HStack(alignment: .firstTextBaseline, spacing: 8) {
                                Text(speed.map { String(Int($0)) } ?? "—")
                                    .font(.system(size: height * 0.095, weight: .regular))
                                    .monospacedDigit().foregroundStyle(trackWhite.opacity(0.8))
                                    .accessibilityIdentifier("track-speed")
                                Text("km/h").font(.system(size: 12)).foregroundStyle(trackWhite.opacity(0.5))
                            }
                        }
                        .frame(maxWidth: .infinity, alignment: .leading)
                    }
                    .frame(maxHeight: .infinity)
                    HStack {
                        Text("RPM × 1000")
                        Spacer()
                        if rpm == nil { Text(connection.stateDescription(for: .rpm)) }
                    }
                    .font(.system(size: 10, weight: .medium)).tracking(1)
                    .foregroundStyle(trackWhite.opacity(0.4))
                }
                .padding(.horizontal, 22).padding(.vertical, 8)
            }
        }
        .background(Color(red: 0.035, green: 0.043, blue: 0.052).ignoresSafeArea())
        .statusBarHidden().persistentSystemOverlays(.hidden)
    }

    private var header: some View {
        HStack(spacing: 12) {
            Button(action: goHome) {
                Image(systemName: "house").font(.system(size: 18, weight: .medium))
                    .frame(width: 48, height: 44).contentShape(Rectangle())
            }
            .buttonStyle(.plain).accessibilityLabel("返回主页")
            .accessibilityIdentifier("track-home-button")
            Text("SPORT").italic().tracking(1.5).font(.system(size: 15, weight: .medium))
                .padding(.horizontal, 9).padding(.vertical, 5).background(trackRed)
            Text("TRACK").italic().tracking(2).font(.system(size: 13, weight: .medium))
            Spacer(minLength: 8)
            InstrumentStylePicker(selection: $styleID, accent: trackWhite)
            ConnectionBadge(connection: connection)
            if !connection.isMonitoring {
                Button(connection.isBusy ? "停止" : "连接") {
                    if connection.isBusy { connection.disconnect() } else { connect() }
                }
                .font(.system(size: 13, weight: .medium)).frame(minWidth: 44, minHeight: 44)
            }
        }
        .foregroundStyle(trackWhite).tint(trackWhite)
        .frame(height: 44)
    }
}

private struct TrackRPMRibbon: View {
    let rpm: Double?
    var body: some View {
        Canvas { context, size in
            let left: CGFloat = 3
            let span = max(1, size.width - 16)
            let bottom = max(20, size.height - 25)
            let count = SportRPMScale.segmentCount
            let lit = SportRPMScale.litSegments(rpm: rpm)
            let gap = max(2, min(4, size.width * 0.006))
            for index in 0..<count {
                let t = CGFloat(index) / CGFloat(count - 1)
                let barHeight = bottom * (0.42 + 0.55 * min(t / 0.82, 1))
                let x0 = left + CGFloat(index) / CGFloat(count) * span + gap / 2
                let x1 = left + CGFloat(index + 1) / CGFloat(count) * span - gap / 2
                let skew = min(span / CGFloat(count) * 0.65, barHeight * 0.22)
                var bar = Path()
                bar.move(to: CGPoint(x: x0 + skew, y: bottom - barHeight))
                bar.addLine(to: CGPoint(x: x1 + skew, y: bottom - barHeight))
                bar.addLine(to: CGPoint(x: x1, y: bottom))
                bar.addLine(to: CGPoint(x: x0, y: bottom))
                bar.closeSubpath()
                let atRPM = (Double(index) + 0.5) / Double(count) * SportRPMScale.maximum
                let tint = atRPM >= 6500 ? trackRed : atRPM >= 5500 ? trackAmber : trackWhite
                context.fill(bar, with: .color(tint.opacity(index < lit ? 1 : 0.16)))
            }
            for mark in 0...7 {
                let text = Text(String(mark)).font(.system(size: 13))
                    .foregroundStyle(mark >= 6 ? trackRed : trackWhite.opacity(0.7))
                context.draw(text, at: CGPoint(x: left + CGFloat(mark) / 7 * span, y: bottom + 18),
                             anchor: mark == 0 ? .leading : mark == 7 ? .trailing : .center)
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("赛道完整转速量程，零至七千转")
        .accessibilityValue(rpm.map { "当前 \(Int($0)) 转" } ?? "暂无有效转速数据")
        .accessibilityIdentifier("track-rpm-ribbon")
    }
}
