import SwiftUI

enum MonitorPalette {
    static let background = Color(red: 0.035, green: 0.045, blue: 0.055)
    static let surface = Color(red: 0.085, green: 0.105, blue: 0.115)
    static let elevated = Color(red: 0.115, green: 0.14, blue: 0.15)
    static let accent = Color(red: 0.62, green: 0.96, blue: 0.78)
    static let muted = Color(red: 0.58, green: 0.64, blue: 0.65)
    static let border = Color.white.opacity(0.09)
}

private let homeBackground = MonitorPalette.background

struct HomeView: View {
    let openOBD: () -> Void
    let openRound: () -> Void

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 14) {
                Text("OBD Monitor")
                    .font(.largeTitle.weight(.bold))
                    .accessibilityAddTraits(.isHeader)
                    .padding(.bottom, 12)
                moduleButton("手机直连 OBD", detail: "仪表、车辆状态和燃油",
                             symbol: "speedometer", action: openOBD)
                    .accessibilityIdentifier("open-phone-obd")
                moduleButton("圆盘", detail: "校时和油量同步",
                             symbol: "circle.hexagongrid.fill", action: openRound)
                    .accessibilityIdentifier("round-display")
            }
            .padding(20)
            .frame(maxWidth: 600)
            .frame(maxWidth: .infinity)
        }
        .background(homeBackground.ignoresSafeArea())
    }

    private func moduleButton(_ title: String, detail: String, symbol: String,
                              action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 16) {
                Image(systemName: symbol)
                    .font(.title2)
                    .foregroundStyle(MonitorPalette.accent)
                    .frame(width: 54, height: 54)
                    .background(MonitorPalette.accent.opacity(0.12), in: RoundedRectangle(cornerRadius: 16))
                    .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 5) {
                    Text(title).font(.headline)
                    Text(detail).font(.subheadline).foregroundStyle(MonitorPalette.muted)
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                Image(systemName: "chevron.right")
                    .font(.subheadline.weight(.semibold))
                    .foregroundStyle(MonitorPalette.accent)
                    .accessibilityHidden(true)
            }
            .padding(17)
            .background(MonitorPalette.surface, in: RoundedRectangle(cornerRadius: 22))
            .overlay(RoundedRectangle(cornerRadius: 22).stroke(MonitorPalette.border, lineWidth: 1))
        }
        .buttonStyle(.plain)
    }
}

struct PhoneOBDHomeView: View {
    @ObservedObject var connection: OBDConnection
    let openModule: (MonitorModule) -> Void
    let connect: () -> Void
    let showDemoSettings: () -> Void
    let close: () -> Void

    var body: some View {
        GeometryReader { geometry in
            let isWide = geometry.size.width > 700
            ScrollView {
                VStack(alignment: .leading, spacing: 22) {
                    HStack(spacing: 12) {
                        Button(action: close) {
                            Image(systemName: "chevron.left")
                                .font(.headline)
                                .frame(width: 44, height: 44)
                                .background(MonitorPalette.surface, in: RoundedRectangle(cornerRadius: 13))
                        }
                        .tint(MonitorPalette.accent)
                        .accessibilityLabel("返回首页")
                        Text("手机直连 OBD")
                            .font(.title2.bold())
                            .accessibilityAddTraits(.isHeader)
                        Spacer(minLength: 0)
                    }
                    driveCard(isWide: isWide)
                    LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 12), count: isWide ? 4 : 2), spacing: 12) {
                        ForEach(MonitorModule.allCases) { module in
                            Button { openModule(module) } label: { moduleLabel(module) }
                                .buttonStyle(.plain)
                                .accessibilityIdentifier("module-\(module.rawValue)")
                        }
                    }
                }
                .padding(.horizontal, isWide ? 28 : 20)
                .padding(.top, 20)
                .padding(.bottom, 30)
                .frame(maxWidth: 1080)
                .frame(maxWidth: .infinity)
            }
        }
        .background(homeBackground.ignoresSafeArea())
    }

    private func moduleLabel(_ module: MonitorModule) -> some View {
        let iconSize: CGFloat = (module == .engine || module == .vehicle) ? 20 : 25
        return VStack(alignment: .leading, spacing: 0) {
            Image(systemName: module.symbol)
                .font(.system(size: iconSize, weight: .regular))
                .foregroundStyle(MonitorPalette.accent)
                .frame(width: 44, height: 44)
                .background(MonitorPalette.accent.opacity(0.1), in: RoundedRectangle(cornerRadius: 13))
            Spacer(minLength: 16)
            Text(module.title)
                .font(.system(size: 16, weight: .semibold))
                .foregroundStyle(.white)
            Text(module.subtitle)
                .font(.system(size: 11))
                .foregroundStyle(MonitorPalette.muted)
                .lineLimit(2)
                .padding(.top, 5)
        }
        .padding(17)
        .frame(maxWidth: .infinity, minHeight: 158, alignment: .leading)
        .background(MonitorPalette.surface, in: RoundedRectangle(cornerRadius: 22))
        .overlay(RoundedRectangle(cornerRadius: 22).stroke(MonitorPalette.border, lineWidth: 1))
    }

    private func driveCard(isWide: Bool) -> some View {
        HStack(alignment: .center, spacing: 18) {
            VStack(alignment: .leading, spacing: 0) {
                Text(connection.isDemo ? "演示进行中" : connection.isMonitoring ? "车辆已连接" : connection.isBusy ? "正在连接" : "OBD 未连接")
                    .font(.system(size: isWide ? 34 : 28, weight: .bold, design: .rounded))
                    .foregroundStyle(.white)
                Text(connection.isDemo ? "正在显示模拟车辆数据" : connection.isMonitoring ? "实时车辆数据已就绪" : connection.detail)
                    .font(.subheadline)
                    .foregroundStyle(MonitorPalette.muted)
                    .lineLimit(2)
                    .frame(height: 42, alignment: .topLeading)
                    .padding(.top, 6)
                connectionActions
                    .padding(.top, 20)
            }
            Spacer(minLength: 0)
            if isWide {
                Image(systemName: "steeringwheel")
                    .font(.system(size: 82, weight: .ultraLight))
                    .foregroundStyle(MonitorPalette.accent.opacity(0.55))
                    .frame(width: 140, height: 140)
                    .overlay(Circle().stroke(MonitorPalette.accent.opacity(0.2), lineWidth: 1))
            }
        }
        .padding(isWide ? 28 : 21)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(
            LinearGradient(colors: [MonitorPalette.elevated, MonitorPalette.surface], startPoint: .topLeading, endPoint: .bottomTrailing),
            in: RoundedRectangle(cornerRadius: 26)
        )
        .overlay(RoundedRectangle(cornerRadius: 26).stroke(MonitorPalette.accent.opacity(0.2), lineWidth: 1))
    }

    private var connectionActions: some View {
        HStack(spacing: 12) {
            Button {
                if connection.isMonitoring || connection.isBusy { connection.disconnect() }
                else { connect() }
            } label: {
                Label(connection.isDemo ? "结束演示" : (connection.isMonitoring || connection.isBusy ? "断开连接" : "连接车辆"),
                      systemImage: connection.isMonitoring || connection.isBusy ? "stop.fill" : "antenna.radiowaves.left.and.right")
                    .font(.subheadline.weight(.semibold)).frame(maxWidth: .infinity).padding(.vertical, 14)
                    .foregroundStyle(homeBackground).background(MonitorPalette.accent, in: RoundedRectangle(cornerRadius: 14))
            }.buttonStyle(.plain)
            Button(connection.isDemo ? "演示设置" : "演示体验", action: showDemoSettings)
                .font(.subheadline.weight(.semibold))
                .foregroundStyle(.white)
                .padding(.horizontal, 12)
                .frame(height: 47)
                .background(Color.white.opacity(0.08), in: RoundedRectangle(cornerRadius: 14))
                .buttonStyle(.plain)
        }
    }
}

struct MonitorConnectionBadge: View {
    @ObservedObject var connection: OBDConnection
    var body: some View {
        HStack(spacing: 8) {
            if connection.isBusy { ProgressView().controlSize(.mini).tint(MonitorPalette.accent) }
            else {
                Circle().fill(connection.isDemo ? Color.orange : (connection.isMonitoring ? MonitorPalette.accent : MonitorPalette.muted))
                    .frame(width: 7, height: 7)
            }
            Text(connection.isDemo ? "模拟" : connection.status)
                .font(.system(size: 12, weight: .semibold))
                .foregroundStyle(connection.isDemo ? Color.orange : .white)
                .lineLimit(1)
        }
        .padding(.horizontal, 11).padding(.vertical, 9)
        .background(MonitorPalette.surface, in: Capsule())
        .overlay(Capsule().stroke(MonitorPalette.border, lineWidth: 1))
    }
}

struct ConnectionBadge: View {
    @ObservedObject var connection: OBDConnection
    var body: some View {
        HStack(spacing: 7) {
            Circle().fill(connection.isDemo ? Color.orange : (connection.isMonitoring ? Color.mint : Color.gray))
                .frame(width: 6, height: 6)
            Text(connection.isDemo ? "模拟" : connection.status)
                .font(.system(size: 12, weight: .medium))
                .foregroundStyle(connection.isDemo ? Color.orange : .secondary)
        }
    }
}

struct MetricModuleView: View {
    @ObservedObject var connection: OBDConnection
    let module: MonitorModule
    let connect: () -> Void
    let goHome: () -> Void
    private var items: [MetricDisplayItem] {
        if module == .engine {
            return [VehicleMetric.rpm, .coolant, .oil, .ignitionAdvance].map(MetricDisplayItem.measured)
                + [.calculated(.manifoldGaugePressure)]
                + [VehicleMetric.manifoldPressure, .barometricPressure, .intakeTemperature, .massAirFlow,
                   .engineLoad, .throttlePosition, .acceleratorPosition].map(MetricDisplayItem.measured)
        }
        return [VehicleMetric.speed, .ambientTemperature, .voltage].map(MetricDisplayItem.measured)
    }

    var body: some View {
        GeometryReader { geometry in
            TimelineView(.periodic(from: .now, by: 0.5)) { _ in
                VStack(alignment: .leading, spacing: 22) {
                    HStack(spacing: 13) {
                        Button(action: goHome) {
                            Image(systemName: "chevron.left")
                                .font(.system(size: 15, weight: .bold))
                                .frame(width: 40, height: 40)
                                .background(MonitorPalette.surface, in: RoundedRectangle(cornerRadius: 13))
                        }
                        .tint(MonitorPalette.accent).accessibilityLabel("返回主页")
                        VStack(alignment: .leading, spacing: 2) {
                            Text("车辆数据")
                                .font(.system(size: 11, weight: .bold, design: .monospaced))
                                .tracking(1.5).foregroundStyle(MonitorPalette.accent)
                            Text(module.title).font(.system(size: 22, weight: .bold, design: .rounded))
                        }
                        Spacer()
                        MonitorConnectionBadge(connection: connection)
                    }
                    if !connection.isMonitoring && !connection.isBusy {
                        Button(action: connect) {
                            Label("连接车辆以查看实时数据", systemImage: "antenna.radiowaves.left.and.right")
                                .font(.subheadline.weight(.semibold))
                                .frame(maxWidth: .infinity, alignment: .leading)
                                .padding(16)
                                .background(MonitorPalette.elevated, in: RoundedRectangle(cornerRadius: 16))
                        }
                        .tint(MonitorPalette.accent)
                    }
                    if items.allSatisfy({ !connection.shouldDisplay($0) }) {
                        ContentUnavailableView(connection.isMonitoring ? "暂无可显示的数据" : "连接车辆以查看数据",
                                               systemImage: "gauge.with.dots.needle.0percent")
                            .frame(maxHeight: .infinity)
                    } else {
                        ScrollView {
                            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 12), count: geometry.size.width > 600 ? 3 : 2), spacing: 12) {
                                ForEach(items.filter { connection.shouldDisplay($0) }) { item in
                                    switch item {
                                    case .measured(let metric): MetricCard(connection: connection, metric: metric)
                                    case .calculated(let metric): CalculatedMetricCard(connection: connection, metric: metric)
                                    }
                                }
                            }
                        }
                    }
                }.padding(20)
            }
        }
        .background(homeBackground.ignoresSafeArea())
    }
}

struct MetricCard: View {
    @ObservedObject var connection: OBDConnection
    let metric: VehicleMetric
    var compact = false
    private var accent: Color {
        switch metric { case .coolant, .intakeTemperature, .ambientTemperature: return .cyan
        case .oil: return .orange
        case .voltage: return .purple
        default: return .mint }
    }
    var body: some View {
        let value = connection.value(for: metric)
        MetricValueCard(title: metric.title, value: value.map(metric.format), unit: metric.unit, accent: accent,
                        compact: compact, animateNumber: metric == .rpm,
                        unavailableText: value == nil ? connection.stateDescription(for: metric) : nil)
            .accessibilityIdentifier("metric-" + metric.rawValue)
    }
}

struct CalculatedMetricCard: View {
    @ObservedObject var connection: OBDConnection
    let metric: CalculatedMetric
    var body: some View {
        MetricValueCard(title: metric.title, value: connection.value(for: metric).map(metric.format),
                        unit: metric.unit, accent: .orange)
            .accessibilityIdentifier("metric-" + metric.rawValue)
    }
}

private struct MetricValueCard: View {
    let title: String
    let value: String?
    let unit: String
    let accent: Color
    var compact = false
    var animateNumber = false
    var unavailableText: String? = nil

    var body: some View {
        VStack(alignment: .leading, spacing: compact ? 9 : 17) {
            RoundedRectangle(cornerRadius: 2)
                .fill(accent)
                .frame(width: 24, height: 3)
            Text(title)
                .font(compact ? .caption : .subheadline.weight(.medium))
                .foregroundStyle(MonitorPalette.muted).lineLimit(2)
            HStack(alignment: .firstTextBaseline, spacing: 4) {
                Text(value ?? "—")
                    .font(.system(size: compact ? 25 : 38, weight: .medium, design: .rounded))
                    .monospacedDigit().foregroundStyle(accent).lineLimit(1).minimumScaleFactor(0.5)
                    .contentTransition(.numericText())
                    .animation(animateNumber && value != nil ? .linear(duration: 0.16) : nil, value: value)
                Text(unit).font(.system(size: compact ? 10 : 12)).foregroundStyle(.secondary)
            }
            if !compact, let unavailableText {
                Text(unavailableText).font(.caption2).foregroundStyle(.secondary)
            }
        }
        .padding(compact ? 13 : 18)
        .frame(maxWidth: .infinity, minHeight: compact ? 92 : 132, alignment: .leading)
        .background(MonitorPalette.surface, in: RoundedRectangle(cornerRadius: compact ? 15 : 20))
        .overlay(RoundedRectangle(cornerRadius: compact ? 15 : 20).stroke(MonitorPalette.border, lineWidth: 1))
        .accessibilityElement(children: .combine)
    }
}
