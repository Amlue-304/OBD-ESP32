import SwiftUI

private let retroRed = Color(red: 0.96, green: 0.10, blue: 0.16)
private let retroWhite = Color(red: 0.94, green: 0.95, blue: 0.97)

/// A 2D theme only; all motion consumes the same shared, read-only OBD session.
struct RetroDashboardView: View {
    @ObservedObject var connection: OBDConnection
    @Binding var styleID: String
    let connect: () -> Void
    let goHome: () -> Void
    @AppStorage("retroHighRevEnabled") private var highRevEnabled = true
    @AppStorage("retroHighRevThreshold") private var highRevThreshold = 5000
    @State private var highRev = RetroHighRevMode()
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.scenePhase) private var scenePhase

    // Keep the independently animated instruments separate from the controls.
    var body: some View {
        lifecycleContent
            .background(RetroScreenBackground(active: highRev.phase == .active))
            .overlay(RetroScreenTint(active: highRev.phase == .active))
            .statusBarHidden()
            .persistentSystemOverlays(.hidden)
    }

    private var lifecycleContent: AnyView {
        let readings = AnyView(dashboardLayout
            .onChange(of: sample(.rpm), initial: true) { _, _ in updateHighRev() }
            .onChange(of: highRevEnabled) { _, _ in updateHighRev() }
            .onChange(of: highRevThreshold) { _, _ in updateHighRev() })
        return AnyView(readings
            .onChange(of: scenePhase) { _, phase in
                if phase == .active { updateHighRev() } else { highRev.reset() }
            }
            .onDisappear { highRev.reset() })
    }

    private var dashboardLayout: AnyView {
        AnyView(GeometryReader { geometry in
            dashboardLayers(size: geometry.size)
                .frame(width: geometry.size.width, height: geometry.size.height)
        }
        .task(id: scenePhase) {
            guard scenePhase == .active else { return }
            // Drive state outside layout. Recreating a periodic TimelineView from
            // .now while its date callback mutates this view can feed layout back
            // into itself, starving rotation and touches on a physical iPhone.
            while !Task.isCancelled {
                updateHighRev()
                do { try await Task.sleep(for: .milliseconds(250)) }
                catch { return }
            }
        })
    }

    private func dashboardLayers(size: CGSize) -> AnyView {
        AnyView(ZStack {
            horizon(size: size)
            instrumentLayers(size: size)
            controlLayers(size: size)
        })
    }

    private func horizon(size: CGSize) -> AnyView {
        AnyView(ZStack {
            Ellipse()
                .fill(retroRed.opacity(0.13))
                .frame(width: size.width * 0.84, height: 14)
                .blur(radius: 16)
                .position(x: size.width * 0.5, y: size.height * 0.27)
            Rectangle()
                .fill(LinearGradient(colors: [.clear, retroRed.opacity(0.55), .clear], startPoint: .leading, endPoint: .trailing))
                .frame(width: size.width * 0.86, height: 1)
                .position(x: size.width * 0.5, y: size.height * 0.27)
        })
    }

    private func instrumentLayers(size: CGSize) -> AnyView {
        AnyView(ZStack {
            RetroAnimatedReading(sample: sample(.speed)) { speed in speedReadout(speed) }
                .frame(width: size.width * 0.36, height: size.height * 0.25)
                .position(x: size.width * 0.435, y: size.height * 0.13)
            enginePanel
                .frame(width: size.width * 0.245, height: size.height * 0.61)
                .position(x: size.width * 0.125, y: size.height * 0.61)
            RetroAnimatedReading(sample: sample(.rpm)) { rpm in
                RetroTachometer(rpm: rpm, gear: connection.demoGearText, overdrive: highRev.phase == .active)
            }
                .frame(width: size.width * 0.38, height: size.height * 0.70)
                .position(x: size.width * 0.435, y: size.height * 0.64)
            carPanel
                .frame(width: size.width * 0.35, height: size.height * 0.61)
                .position(x: size.width * 0.825, y: size.height * 0.625)
        })
    }

    private func controlLayers(size: CGSize) -> AnyView {
        AnyView(ZStack {
            highRevBanner
                .frame(width: size.width * 0.40, height: size.height * 0.16)
                .position(x: size.width * 0.435, y: size.height * 0.355)
                .allowsHitTesting(false)
            headerControls
                .frame(width: size.width, height: 48)
                .position(x: size.width * 0.5, y: 25)
            footer
                .frame(width: size.width * 0.35)
                .position(x: size.width * 0.825, y: size.height - 22)
            simulationControls
                .frame(width: size.width * 0.38, height: 44)
                .position(x: size.width * 0.435, y: size.height - 23)
        })
    }

    private var headerControls: some View {
        HStack(spacing: 12) {
            Button(action: goHome) {
                Image(systemName: "house")
                    .font(.system(size: 18, weight: .medium))
                    .frame(width: 48, height: 44)
                    .background(Color.white.opacity(0.045), in: RoundedRectangle(cornerRadius: 10))
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain).accessibilityLabel("返回主页")
            .accessibilityIdentifier("retro-home-button")
            RetroWordmark()
                .fill(retroWhite.opacity(0.6), style: FillStyle(eoFill: true))
                .frame(width: 73, height: 17)
                .accessibilityLabel("复古仪表")
            Spacer(minLength: 0)
            Menu {
                Toggle("启用高转视觉模式", isOn: $highRevEnabled)
                Picker("触发转速", selection: $highRevThreshold) {
                    Text("4000 rpm").tag(4000)
                    Text("5000 rpm").tag(5000)
                    Text("6000 rpm").tag(6000)
                }
                Text("仅仪表效果，不表示车辆状态")
            } label: {
                Text("HI-REV")
                    .font(.system(size: 11, weight: .black)).italic()
                    .foregroundStyle(highRevEnabled ? retroRed : retroWhite.opacity(0.4))
                    .padding(.horizontal, 10).frame(minHeight: 44)
                    .background(retroRed.opacity(0.06), in: RoundedRectangle(cornerRadius: 10))
            }
            .accessibilityLabel("高转视觉模式设置")
            .accessibilityIdentifier("retro-highRev-settings")
            InstrumentStylePicker(selection: $styleID, accent: retroWhite)
        }
        .foregroundStyle(retroWhite)
        .padding(.horizontal, 4)
    }

    private func updateHighRev() {
        guard scenePhase == .active else { highRev.reset(); return }
        highRev.update(sample: sample(.rpm), now: ProcessInfo.processInfo.systemUptime,
                    enabled: highRevEnabled, threshold: highRevThreshold)
    }

    @ViewBuilder private var highRevBanner: some View {
        if highRev.phase != .normal {
            TimelineView(.animation(minimumInterval: 1.0 / 30,
                                    paused: reduceMotion || highRev.phase != .flashing || scenePhase != .active)) { _ in
                Text("vetc is the best")
                    .font(.custom("AvenirNextCondensed-HeavyItalic", size: highRev.phase == .flashing ? 43 : 34))
                    .tracking(1.2)
                    .foregroundStyle(LinearGradient(colors: [.white, Color(red: 1, green: 0.84, blue: 0.74)],
                                                     startPoint: .top, endPoint: .bottom))
                    .shadow(color: retroRed.opacity(0.65), radius: highRev.phase == .flashing ? 8 : 3)
                    .minimumScaleFactor(0.65).lineLimit(1)
                    .opacity(highRev.textOpacity(at: ProcessInfo.processInfo.systemUptime, reducedMotion: reduceMotion))

            }
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(highRev.phase == .flashing ? "vetc is the best，视觉效果正在开启" : "vetc is the best")
            .accessibilityIdentifier("retro-highRev-state")
        }
    }

    private func sample(_ metric: VehicleMetric) -> RetroReadoutSample {
        RetroReadoutSample(value: connection.shouldDisplay(metric) ? connection.value(for: metric) : nil,
                           time: connection.readings[metric]?.uptime,
                           maximumAge: metric.staleAfter(in: .retro, intervalScale: connection.vehicleProtocol?.pollingScale ?? 1),
                           isDemo: connection.isDemo)
    }

    private func speedReadout(_ speed: Double?) -> some View {
        GeometryReader { geometry in
            let size = geometry.size
            ZStack {
                // The original cluster's raised, trapezoidal speed pod and side LED fins.
                Path { p in
                    p.move(to: CGPoint(x: size.width * 0.21, y: 5))
                    p.addLine(to: CGPoint(x: size.width * 0.79, y: 5))
                    p.addLine(to: CGPoint(x: size.width * 0.88, y: size.height * 0.90))
                    p.addQuadCurve(to: CGPoint(x: size.width * 0.12, y: size.height * 0.90),
                                   control: CGPoint(x: size.width * 0.5, y: size.height * 0.71))
                    p.closeSubpath()
                }
                .fill(LinearGradient(colors: highRev.phase == .active
                    ? [Color(red: 0.18, green: 0.025, blue: 0.033), Color(red: 0.10, green: 0.008, blue: 0.015)]
                    : [Color(white: 0.065), .black], startPoint: .top, endPoint: .bottom))
                HStack(spacing: 7) {
                    speedFins(mirrored: false)
                    HStack(alignment: .firstTextBaseline, spacing: 5) {
                        Text(speed.map { String(format: "%.0f", $0) } ?? "—")
                            .font(.system(size: min(size.height * 0.72, 66), weight: .bold, design: .rounded))
                            .italic().monospacedDigit().foregroundStyle(retroWhite)
                            .shadow(color: .white.opacity(0.18), radius: 3)
                            .frame(minWidth: size.width * 0.43, alignment: .trailing)
                            .minimumScaleFactor(0.65).lineLimit(1)
                        Text("km/h").font(.system(size: 10, weight: .semibold)).italic()
                            .foregroundStyle(retroWhite.opacity(0.65))
                    }
                    speedFins(mirrored: true)
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                .offset(y: -2)
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("车速")
        .accessibilityValue(speed.map { "\(Int($0)) km/h" } ?? "暂无有效数据")
        .accessibilityIdentifier("retro-speed")
    }

    private func speedFins(mirrored: Bool) -> some View {
        VStack(spacing: 3) {
            ForEach(0..<4) { index in
                ParallelogramStripe()
                    .fill(retroRed.opacity(0.25 + Double(index) * 0.20))
                    .frame(width: 12 + CGFloat(index) * 3, height: 5)
            }
        }
        .scaleEffect(x: mirrored ? -1 : 1, y: 1)
        .shadow(color: retroRed.opacity(0.3), radius: 5)
        .accessibilityHidden(true)
    }

    private var enginePanel: some View {
        VStack(alignment: .leading, spacing: 5) {
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                Text("F20C").font(.system(size: 22, weight: .black, design: .rounded)).italic()
                    .foregroundStyle(retroWhite)
                Text("DOHC").font(.system(size: 8, weight: .bold)).tracking(1).foregroundStyle(retroRed)
            }
            Text("2.0  /  动态示意")
                .font(.system(size: 7, weight: .medium)).tracking(1.2).foregroundStyle(retroWhite.opacity(0.35))
            RetroEngineView(input: engineInput)
                .frame(maxWidth: .infinity, maxHeight: .infinity)
        }
        .padding(.top, 3)
    }

    private var engineInput: RetroEngineInput {
        let scale = connection.vehicleProtocol?.pollingScale ?? 1
        return RetroEngineInput(
            rpm: connection.shouldDisplay(.rpm) ? connection.value(for: .rpm) : nil,
            rpmTime: connection.readings[.rpm]?.uptime,
            rpmMaximumAge: VehicleMetric.rpm.staleAfter(in: .retro, intervalScale: scale),
            throttle: connection.shouldDisplay(.throttlePosition) ? connection.value(for: .throttlePosition) : nil,
            throttleTime: connection.readings[.throttlePosition]?.uptime,
            throttleMaximumAge: VehicleMetric.throttlePosition.staleAfter(in: .retro, intervalScale: scale),
            demoGear: connection.isDemo ? connection.demoGear : nil,
            isDemo: connection.isDemo)
    }

    private var simulationControls: some View {
        HStack(spacing: 10) {
            Button { connection.startDemo() } label: {
                Label("开始模拟", systemImage: "play.fill")
                    .frame(minWidth: 76, minHeight: 44)
            }
            .disabled(connection.isDemo || connection.isMonitoring || connection.isBusy)
            .accessibilityIdentifier("retro-start-simulation")
            .accessibilityHint("从启动、怠速开始，自动演示加速和换挡；需先断开车辆连接")
            Button { connection.disconnect() } label: {
                Label("结束模拟", systemImage: "stop.fill")
                    .frame(minWidth: 76, minHeight: 44)
            }
            .disabled(!connection.isDemo)
            .accessibilityIdentifier("retro-stop-simulation")
        }
        .font(.system(size: 11, weight: .medium))
        .buttonStyle(RetroSimulationButtonStyle())
    }

    private var carInput: RetroCarInput {
        RetroCarInput(speed: connection.shouldDisplay(.speed) ? connection.value(for: .speed) : nil,
                      time: connection.readings[.speed]?.uptime,
                      maximumAge: VehicleMetric.speed.staleAfter(in: .retro, intervalScale: connection.vehicleProtocol?.pollingScale ?? 1),
                      demoGear: connection.isDemo ? connection.demoGear : nil,
                      isDemo: connection.isDemo)
    }

    private var carPanel: some View {
        GeometryReader { geometry in
            let size = geometry.size
            ZStack(alignment: .topLeading) {
                VStack(alignment: .leading, spacing: 11) {
                    RetroWordmark()
                        .fill(LinearGradient(stops: [
                            .init(color: .white, location: 0),
                            .init(color: Color(white: 0.86), location: 0.42),
                            .init(color: Color(white: 0.50), location: 0.48),
                            .init(color: Color(white: 0.90), location: 0.57),
                            .init(color: Color(white: 0.68), location: 1)
                        ], startPoint: .top, endPoint: .bottom), style: FillStyle(eoFill: true))
                        .background {
                            RetroWordmark().fill(retroRed, style: FillStyle(eoFill: true)).offset(y: 1.5)
                        }
                        .frame(width: size.width * 0.94, height: size.width * 0.12)
                        .accessibilityLabel("复古仪表")
                    HStack(spacing: 10) {
                        ParallelogramStripe().fill(retroRed).frame(width: 24, height: 3)
                        Text("AP1  /  ROADSTER").font(.system(size: 8, weight: .medium)).tracking(2)
                            .foregroundStyle(retroWhite.opacity(0.4))
                    }
                }
                .padding(.leading, size.width * 0.06)
                RetroCarView(input: carInput)
                    .frame(width: size.width, height: size.height * 0.68)
                    .position(x: size.width * 0.5, y: size.height * 0.70)
            }
        }
    }

    private var footer: some View {
        HStack(spacing: 14) {
            ConnectionBadge(connection: connection)
            if !connection.isMonitoring {
                Button(connection.isBusy ? "停止连接" : "连接车辆") {
                    if connection.isBusy { connection.disconnect() } else { connect() }
                }
                .font(.system(size: 11, weight: .medium)).tint(retroRed)
                .frame(minWidth: 60, minHeight: 44)
            }
        }
    }
}

private struct RetroSimulationButtonStyle: ButtonStyle {
    @Environment(\.isEnabled) private var isEnabled
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .foregroundStyle(isEnabled ? retroRed : retroWhite.opacity(0.24))
            .padding(.horizontal, 9)
            .background(retroRed.opacity(isEnabled ? (configuration.isPressed ? 0.20 : 0.075) : 0.025),
                        in: RoundedRectangle(cornerRadius: 9))
            .overlay(RoundedRectangle(cornerRadius: 9).stroke(retroRed.opacity(isEnabled ? 0.30 : 0.08), lineWidth: 1))
    }
}

private struct RetroTachometer: View {
    let rpm: Double?
    let gear: String?
    let overdrive: Bool

    var body: some View {
        AnyView(GeometryReader { geometry in
            let center = CGPoint(x: geometry.size.width / 2, y: geometry.size.height * 0.78)
            let radius = min(geometry.size.width * 0.42, geometry.size.height * 0.75)
            ZStack {
                if let gear {
                    RetroInkGear(gear: gear).equatable()
                        .frame(width: radius * 1.9, height: radius * 1.7)
                        .position(x: center.x, y: center.y - radius * 0.55)
                        .accessibilityLabel("模拟档位 \(gear)")
                }
                Canvas { context, _ in
                    func point(_ angle: Double, _ r: CGFloat) -> CGPoint {
                        let radians = angle * .pi / 180
                        return CGPoint(x: center.x + cos(radians) * r, y: center.y + sin(radians) * r)
                    }
                    func arc(_ r: CGFloat, start: Double = 180, end: Double = 360) -> Path {
                        Path { $0.addArc(center: center, radius: r, startAngle: .degrees(start), endAngle: .degrees(end), clockwise: false) }
                    }
                    let bandRadius = radius * 0.905
                    let bandWidth = radius * 0.19
                    context.stroke(arc(bandRadius), with: .color(retroRed.opacity(0.085)), lineWidth: bandWidth)
                    context.stroke(arc(radius), with: .color(retroWhite.opacity(0.22)), lineWidth: 1)
                    context.stroke(arc(radius * 0.81), with: .color(retroRed.opacity(0.22)), lineWidth: 1)
                    if let fraction = RetroRPMScale.fraction(rpm: rpm), fraction > 0 {
                        // Fill the complete tick band, with a restrained LED halo outside it.
                        let progress = arc(bandRadius, end: 180 + fraction * 180)
                        var glow = context
                        glow.addFilter(.blur(radius: overdrive ? 8 : 5))
                        glow.stroke(progress, with: .color(retroRed.opacity(overdrive ? 0.72 : 0.48)), lineWidth: bandWidth + 3)
                        context.stroke(progress, with: .linearGradient(Gradient(colors: [
                            Color(red: 0.55, green: 0.015, blue: 0.025), retroRed,
                            Color(red: 1, green: overdrive ? 0.65 : 0.32, blue: overdrive ? 0.40 : 0.25)]),
                            startPoint: CGPoint(x: center.x, y: center.y),
                            endPoint: CGPoint(x: center.x, y: center.y - radius)), lineWidth: bandWidth)
                        context.stroke(arc(radius - 1, end: 180 + fraction * 180),
                                       with: .color(Color(red: 1, green: 0.45, blue: 0.4)), lineWidth: 1)
                    }
                    for tick in 0...45 {
                        let major = tick.isMultiple(of: 5)
                        let angle = 180 + Double(tick) * 4
                        var line = Path()
                        line.move(to: point(angle, radius * 0.975))
                        line.addLine(to: point(angle, radius * (major ? 0.84 : 0.925)))
                        let isLit = RetroRPMScale.fraction(rpm: rpm).map { $0 > 0 && Double(tick) / 45 <= $0 } ?? false
                        let color = isLit ? Color.white.opacity(major ? 0.96 : 0.55) : (tick >= 35 ? retroRed.opacity(0.45) : retroWhite.opacity(major ? 0.9 : 0.38))
                        context.stroke(line, with: .color(color), lineWidth: major ? 2.5 : 1)
                        if major {
                            let label = Text("\(tick / 5)")
                                .font(.system(size: radius * 0.11, weight: .medium, design: .rounded))
                                .foregroundStyle(tick >= 35 ? retroRed : retroWhite)
                            context.draw(label, at: point(angle, radius * 1.12))
                        }
                    }
                    if let rpm, RetroRPMScale.fraction(rpm: rpm) != nil {
                        let angle = RetroRPMScale.angle(rpm: rpm)
                        let tip = point(angle, radius * 0.86)
                        let tail = point(angle, radius * 0.48)
                        var needle = Path()
                        needle.move(to: tail); needle.addLine(to: tip)
                        context.stroke(needle, with: .color(retroWhite), style: StrokeStyle(lineWidth: 2.5, lineCap: .round))
                    }
                    context.draw(Text("×1000").font(.system(size: 8, weight: .medium)).foregroundStyle(retroWhite.opacity(0.35)),
                                 at: CGPoint(x: center.x, y: center.y + 13))
                }
                VStack(spacing: 3) {
                    Text(rpm.map { String(format: "%.0f", $0) } ?? "—")
                        .font(.system(size: 32, weight: .medium, design: .monospaced))
                        .monospacedDigit().foregroundStyle(retroWhite)
                    Text("rpm").font(.system(size: 8, weight: .medium)).tracking(1.4)
                        .foregroundStyle(retroWhite.opacity(0.4))
                }
                .frame(width: radius * 1.02)
                .padding(.vertical, 4)
                .shadow(color: .black, radius: 3)
                .position(x: center.x, y: center.y - radius * 0.24)
            }
        }
        )
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("复古转速表，零至九千转")
        .accessibilityValue((rpm.map { "\(Int($0)) rpm" } ?? "暂无有效转速数据") + (gear.map { "，模拟档位 \($0)" } ?? ""))
        .accessibilityIdentifier("retro-tachometer")
    }
}

/// Only the numerical pod and dial redraw at display cadence; the car and controls
/// remain outside this subtree. Raw OBD sample clocks still own freshness.
private struct RetroAnimatedReading<Content: View>: View {
    let sample: RetroReadoutSample
    @ViewBuilder let content: (Double?) -> Content
    @State private var transition = RetroReadoutTransition()
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.scenePhase) private var scenePhase

    var body: some View {
        AnyView(TimelineView(.animation(minimumInterval: 1.0 / 60,
                                paused: reduceMotion || scenePhase != .active || sample.value == nil)) { _ in
            content(transition.value(at: ProcessInfo.processInfo.systemUptime, reducedMotion: reduceMotion))
        }
        )
        .onChange(of: sample, initial: true) { _, value in
            transition.receive(value, now: ProcessInfo.processInfo.systemUptime)
        }
    }
}

private struct RetroScreenBackground: View {
    let active: Bool
    var body: some View {
        ZStack {
            Color.black
            if active {
                LinearGradient(colors: [Color(red: 0.24, green: 0.012, blue: 0.023),
                                        Color(red: 0.39, green: 0.018, blue: 0.035),
                                        Color(red: 0.25, green: 0.008, blue: 0.017)],
                               startPoint: .topLeading, endPoint: .bottomTrailing)
                    .opacity(0.5)
            }
        }
        .ignoresSafeArea()
    }
}

private struct RetroScreenTint: View {
    let active: Bool
    var body: some View {
        retroRed.opacity(active ? 0.0325 : 0)
            .ignoresSafeArea().allowsHitTesting(false).accessibilityHidden(true)
    }
}
